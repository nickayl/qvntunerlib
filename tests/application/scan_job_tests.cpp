#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <optional>
#include <semaphore>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "application/scan_job.hpp"
#include "refusal.hpp"

using namespace qvn::application;
using namespace std::chrono_literals;
using qvn::domain::Frequency;
using qvn::domain::ServiceId;
using qvn::domain::TerrestrialMultiplex;

namespace {

MultiplexKey key(std::uint64_t hertz)
{
    return MultiplexKeyReader().read(TerrestrialMultiplex(Frequency::from_hertz(hertz).value(), 8'000'000u, std::nullopt));
}

std::vector<std::shared_ptr<const qvn::domain::Multiplex>> two_carriers()
{
    return {std::make_shared<TerrestrialMultiplex>(Frequency::from_hertz(498'000'000).value(), 8'000'000u, std::nullopt),
        std::make_shared<TerrestrialMultiplex>(Frequency::from_hertz(546'000'000).value(), 8'000'000u, std::nullopt)};
}

// What a case decides about the tuner the job makes, and what it saw of it.
struct Script {
    std::atomic<int> alive{0};
    std::atomic<int> tunes{0};
    std::counting_semaphore<8> may_tune{8};
    std::counting_semaphore<8> tuning{0};
    std::optional<TunerError> refusal;
    std::optional<std::uint64_t> gone_at;
    bool silent = false;
    bool hold_final_read = false;
    std::binary_semaphore final_reading{0};
    std::binary_semaphore may_read{0};
};

class ScriptedTuner final : public Tuner {
public:
    explicit ScriptedTuner(Script& script) : script_(script) { ++script_.alive; }

    ~ScriptedTuner() override { --script_.alive; }

    std::expected<void, TunerError> tune(const qvn::domain::Multiplex& multiplex) override
    {
        script_.tuning.release();
        script_.may_tune.acquire();
        ++script_.tunes;
        hertz_ = multiplex.frequency().hertz();
        if (script_.gone_at == hertz_) { return std::unexpected(TunerError::gone); }
        if (script_.refusal) {
            return std::unexpected(*script_.refusal);
        }
        return {};
    }

    std::expected<std::vector<ScannedService>, TunerError> read_services() override
    {
        if (script_.hold_final_read && hertz_ == 546000000) {
            script_.final_reading.release();
            script_.may_read.acquire();
        }
        if (script_.silent) {
            return std::vector<ScannedService>{};
        }
        const auto id = static_cast<std::uint16_t>(hertz_ / 1'000'000);
        return std::vector{ScannedService{1, 1, ServiceId(id), std::nullopt, "s"}};
    }

private:
    Script& script_;
    std::uint64_t hertz_ = 0;
};

class RecordingPersistence final : public LineupPersistence {
public:
    std::vector<Channel> load() noexcept override { return {}; }
    std::expected<void, std::string> save(std::span<const Channel> channels) noexcept override
    {
        ++saves;
        if (fail) { return std::unexpected("storage refused"); }
        kept.assign(channels.begin(), channels.end());
        return {};
    }

    int saves = 0;
    bool fail = false;
    std::vector<Channel> kept;
};

class RecordingTelemetry final : public Telemetry {
public:
    void report(TelemetryLevel level, std::string_view site, std::string_view message) override
    {
        notices.push_back({level, std::string(site), std::string(message)});
    }
    struct Notice { TelemetryLevel level; std::string site; std::string message; };
    std::vector<Notice> notices;
};

struct Fixture {
    Script script;
    ChannelNumbering numbering;
    ScanUseCase use_case{numbering, [] {}};
    MultiplexSharing sharing{1, std::chrono::milliseconds(200)};
    Lineup lineup;
    RecordingPersistence persistence;
    RecordingTelemetry telemetry;
    ScanJob job;
    explicit Fixture(std::vector<std::shared_ptr<const qvn::domain::Multiplex>> carriers = two_carriers(),
        ScanJob::Clock clock = std::chrono::steady_clock::now)
        : job(use_case, sharing, lineup, persistence, telemetry, std::move(carriers),
            [this](std::size_t) { return std::make_unique<ScriptedTuner>(script); }, std::move(clock)) {}

    // Waits for the running scan, which a case bounds by its own timeout.
    ScanStatus ended()
    {
        while (job.status().running) {
            std::this_thread::sleep_for(1ms);
        }
        return job.status();
    }

    // Holds the scan inside its first tune until the case lets it on.
    void hold()
    {
        while (script.may_tune.try_acquire()) {
        }
    }
};

} // namespace

TEST_CASE("A scan that completes replaces the line-up and gives the tuner back closed", "[application][scan][job]")
{
    Fixture fixture;

    REQUIRE(fixture.job.start().has_value());
    const ScanStatus status = fixture.ended();

    CHECK(status.outcome == ScanOutcome::completed);
    CHECK(status.asked == 2);
    CHECK(status.total == 2);
    CHECK(status.services == 2);
    CHECK(fixture.lineup.services().size() == 2);
    CHECK(fixture.persistence.saves == 1);
    CHECK(fixture.persistence.kept.size() == 2);
    CHECK(fixture.script.alive == 0);
    CHECK(fixture.sharing.lease<ViewerClaim>(key(498'000'000)).has_value());
}

TEST_CASE("A running scan refuses a second one and holds the tuner against viewers", "[application][scan][job]")
{
    Fixture fixture;
    fixture.hold();
    REQUIRE(fixture.job.start().has_value());
    fixture.script.tuning.acquire();

    CHECK(refusal_of(fixture.job.start()) == ScanStartError::already_running);
    CHECK_FALSE(fixture.sharing.lease<ViewerClaim>(key(498'000'000)).has_value());
    CHECK(fixture.job.status().running);

    fixture.script.may_tune.release(2);
    CHECK(fixture.ended().outcome == ScanOutcome::completed);
    CHECK(fixture.job.start().has_value());
    fixture.script.may_tune.release(2);
    CHECK(fixture.ended().outcome == ScanOutcome::completed);
}

TEST_CASE("A scan is refused while a viewer holds the only tuner", "[application][scan][job]")
{
    Fixture fixture;
    const auto viewer = fixture.sharing.lease<ViewerClaim>(key(498'000'000));
    REQUIRE(viewer.has_value());

    CHECK(refusal_of(fixture.job.start()) == ScanStartError::tuner_busy);
    CHECK_FALSE(fixture.job.status().running);
    CHECK(fixture.script.alive == 0);
}

TEST_CASE("A recording takes the tuner from a scan, which stops and keeps the line-up", "[application][scan][job]")
{
    Fixture fixture;
    REQUIRE(fixture.job.start().has_value());
    fixture.ended();
    const std::size_t kept = fixture.lineup.services().size();
    fixture.hold();
    REQUIRE(fixture.job.start().has_value());
    while (fixture.script.tuning.try_acquire()) {
    }
    while (fixture.script.alive == 0) {
        std::this_thread::sleep_for(1ms);
    }

    auto requested = std::async(std::launch::async, [&fixture] {
        return fixture.sharing.lease<RecordingClaim>(key(546'000'000));
    });
    const auto waiting = requested.wait_for(30ms);
    fixture.script.may_tune.release(2);
    const auto recording = requested.get();
    const ScanStatus status = fixture.ended();
    CHECK(waiting == std::future_status::timeout);

    REQUIRE(recording.has_value());
    CHECK(status.outcome == ScanOutcome::interrupted);
    CHECK(fixture.lineup.services().size() == kept);
    // The revoked scan releasing its share leaves the recording on its tuner.
    CHECK(fixture.sharing.locked_to(0) == key(546'000'000));
}

TEST_CASE("A scan that finds nothing, or loses its tuner, keeps the line-up", "[application][scan][job]")
{
    Fixture fixture;
    REQUIRE(fixture.job.start().has_value());
    fixture.ended();

    fixture.script.silent = true;
    REQUIRE(fixture.job.start().has_value());
    CHECK(fixture.ended().outcome == ScanOutcome::nothing_found);
    CHECK(fixture.lineup.services().size() == 2);

    fixture.script.silent = false;
    fixture.script.refusal = TunerError::gone;
    REQUIRE(fixture.job.start().has_value());
    CHECK(fixture.ended().outcome == ScanOutcome::interrupted);
    CHECK(fixture.lineup.services().size() == 2);
}

TEST_CASE("Destroying the job during a scan stops it after its carrier", "[application][scan][job]")
{
    Fixture fixture;
    Script& script = fixture.script;
    fixture.hold();
    auto job = std::make_unique<ScanJob>(fixture.use_case, fixture.sharing, fixture.lineup, fixture.persistence, fixture.telemetry, two_carriers(),
        [&script](std::size_t) { return std::make_unique<ScriptedTuner>(script); });
    REQUIRE(job->start().has_value());
    script.tuning.acquire();

    std::jthread release([&script] {
        std::this_thread::sleep_for(50ms);
        script.may_tune.release(2);
    });
    job.reset();

    CHECK(script.tunes == 1);
    CHECK(script.alive == 0);
    CHECK(fixture.lineup.services().empty());
}

TEST_CASE("A recording revoking the final service read interrupts rather than publishing a partial scan", "[application][scan][job]")
{
    Fixture fixture;
    REQUIRE(fixture.job.start().has_value());
    fixture.ended();
    const auto old_count = fixture.lineup.services().size();
    fixture.script.hold_final_read = true;
    REQUIRE(fixture.job.start().has_value());
    fixture.script.final_reading.acquire();
    auto requested = std::async(std::launch::async, [&fixture] {
        return fixture.sharing.lease<RecordingClaim>(key(546'000'000));
    });
    const auto waiting = requested.wait_for(30ms);
    fixture.script.may_read.release();
    const auto recording = requested.get();
    CHECK(waiting == std::future_status::timeout);
    REQUIRE(recording);
    CHECK(fixture.ended().outcome == ScanOutcome::interrupted);
    CHECK(fixture.lineup.services().size() == old_count);
    CHECK(fixture.persistence.saves == 1);
}

TEST_CASE("Storage failure does not invalidate a successful scan, and interruptions never save", "[application][scan][job]")
{
    Fixture fixture;
    fixture.persistence.fail = true;
    REQUIRE(fixture.job.start().has_value());
    CHECK(fixture.ended().outcome == ScanOutcome::completed);
    CHECK(fixture.persistence.saves == 1);
    REQUIRE(fixture.telemetry.notices.size() == 1);
    CHECK(fixture.telemetry.notices[0].level == TelemetryLevel::warning);
    CHECK(fixture.telemetry.notices[0].site == "scan.persistence");
    CHECK(fixture.telemetry.notices[0].message == "storage refused");
    CHECK(fixture.lineup.services().size() == 2);
    fixture.script.refusal = TunerError::gone;
    REQUIRE(fixture.job.start().has_value());
    CHECK(fixture.ended().outcome == ScanOutcome::interrupted);
    CHECK(fixture.persistence.saves == 1);
    REQUIRE(fixture.telemetry.notices.size() == 1);
    CHECK(fixture.telemetry.notices[0].level == TelemetryLevel::warning);
    CHECK(fixture.telemetry.notices[0].site == "scan.persistence");
    CHECK(fixture.telemetry.notices[0].message == "storage refused");
    CHECK(fixture.lineup.services().size() == 2);
    fixture.script.refusal.reset();
    fixture.script.silent = true;
    REQUIRE(fixture.job.start().has_value());
    CHECK(fixture.ended().outcome == ScanOutcome::nothing_found);
    CHECK(fixture.persistence.saves == 1);
    CHECK(fixture.lineup.services().size() == 2);
}

TEST_CASE("A resumed scan reports the consumed groups and preserves their service occurrences", "[application][scan][job]")
{
    auto carriers = two_carriers();
    carriers.push_back(std::make_shared<TerrestrialMultiplex>(Frequency::from_hertz(562000000).value(), 8'000'000u, std::nullopt));
    Fixture fixture(std::move(carriers));
    fixture.script.gone_at = 546000000;
    REQUIRE(fixture.job.start().has_value());
    const auto stopped = fixture.ended();
    CHECK(stopped.outcome == ScanOutcome::interrupted);
    CHECK(stopped.asked == 1);
    CHECK(stopped.total == 3);
    CHECK(stopped.services == 1);
    CHECK_FALSE(stopped.resumed_from);
    REQUIRE(stopped.issues.size() == 1);
    CHECK(stopped.issues[0].reason == TunerError::gone);
    CHECK(fixture.persistence.saves == 0);

    fixture.script.gone_at.reset();
    const auto previous_tunes = fixture.script.tunes.load();
    REQUIRE(fixture.job.start().has_value());
    const auto resumed = fixture.ended();
    CHECK(resumed.outcome == ScanOutcome::completed);
    CHECK(resumed.resumed_from == 1);
    CHECK(resumed.asked == 3);
    CHECK(resumed.total == 3);
    CHECK(resumed.services == 3);
    CHECK(fixture.script.tunes == previous_tunes + 2);
    CHECK(fixture.lineup.services().size() == 3);
    CHECK(resumed.issues.empty());
    CHECK(fixture.persistence.saves == 1);
}

TEST_CASE("An interrupted scan resumes within 15 minutes and forgets older occurrences", "[application][scan][job]")
{
    for (const auto delay : {15min + 0ms, 15min + 1ms}) {
        auto now = std::chrono::steady_clock::time_point{};
        Fixture fixture(two_carriers(), [&now] { return now; });
        fixture.script.gone_at = 546000000;
        REQUIRE(fixture.job.start().has_value());
        REQUIRE(fixture.ended().outcome == ScanOutcome::interrupted);
        fixture.script.gone_at.reset();
        now += delay;
        const int before = fixture.script.tunes.load();
        REQUIRE(fixture.job.start().has_value());
        const auto resumed = fixture.ended();
        CHECK(resumed.outcome == ScanOutcome::completed);
        const bool within = delay <= 15min;
        CHECK(resumed.resumed_from == (within ? std::optional<std::size_t>(1) : std::nullopt));
        CHECK(fixture.script.tunes == before + (within ? 1 : 2));
        CHECK(resumed.services == 2);
        CHECK(resumed.issues.empty());
    }
}
