#include <atomic>
#include <chrono>
#include <limits>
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

/// @brief Defines and records a scripted tuner.
struct Script {
    std::atomic<int> alive{0};
    std::atomic<int> tunes{0};
    std::counting_semaphore<8> may_tune{8};
    std::counting_semaphore<8> tuning{0};
    std::optional<TunerError> refusal;
    std::optional<std::uint64_t> gone_at;
    bool silent = false;
    std::vector<std::string> names;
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
        if (!script_.names.empty()) {
            std::vector<ScannedService> services;
            for (std::size_t at = 0; at < script_.names.size(); ++at) {
                services.push_back({1, id, ServiceId(static_cast<std::uint16_t>(at + 1)), std::nullopt, script_.names[at]});
            }
            return services;
        }
        return std::vector{ScannedService{1, 1, ServiceId(id), std::nullopt, "s"}};
    }

private:
    Script& script_;
    std::uint64_t hertz_ = 0;
};

class RecordingPersistence final : public LineupPersistence {
public:
    explicit RecordingPersistence(std::uint64_t initial = 0) : generation_(initial) {}
    std::vector<Channel> load() noexcept override { return {}; }
    std::uint64_t generation() const noexcept override { return generation_; }
    std::expected<std::uint64_t, ScanGenerationError> begin_scan(std::span<const Channel> channels) noexcept override
    {
        if (fail_begin) { return std::unexpected(ScanGenerationError::storage_refused); }
        if (generation_ == (std::numeric_limits<std::uint64_t>::max)()) {
            return std::unexpected(ScanGenerationError::exhausted);
        }
        initial_mapping.assign(channels.begin(), channels.end());
        return ++generation_;
    }
    std::expected<void, std::string> save(std::span<const Channel> channels) noexcept override
    {
        if (hold_save) { saving.release(); may_save.acquire(); }
        ++saves;
        if (fail) { return std::unexpected("storage refused"); }
        kept.assign(channels.begin(), channels.end());
        return {};
    }

    std::uint64_t generation_ = 0;
    bool fail_begin = false;
    std::vector<Channel> initial_mapping;
    int saves = 0;
    bool fail = false;
    bool hold_save = false;
    std::binary_semaphore saving{0};
    std::binary_semaphore may_save{0};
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
        ScanJob::Clock clock = std::chrono::steady_clock::now, std::uint64_t initial_generation = 0)
        : persistence(initial_generation), job(use_case, sharing, lineup, persistence, telemetry, std::move(carriers),
            [this](std::size_t) { return std::make_unique<ScriptedTuner>(script); }, std::move(clock)) {}

    /// @brief Waits for the scan to finish.
    /// @return The final scan status.
    ScanStatus ended()
    {
        while (job.status().running) {
            std::this_thread::sleep_for(1ms);
        }
        return job.status();
    }

    /// @brief Holds the first tune until released.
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
    CHECK(status.generation == 1);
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
    // Revoking the scan preserves the recording lease.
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
    CHECK(resumed.generation == 2);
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

TEST_CASE("Band and preview expose progress by carrier group and preserve it on a cancelled resume", "[application][scan][job][band]")
{
    Fixture fixture;
    const auto before = fixture.job.status();
    REQUIRE(before.band.size() == 2);
    CHECK(before.total == 2);
    CHECK(before.band[0] == ScanBandEntry{*Frequency::from_hertz(498000000), std::nullopt});
    CHECK(before.band[1] == ScanBandEntry{*Frequency::from_hertz(546000000), std::nullopt});
    CHECK(before.preview.empty());
    fixture.script.names = {"Original"};
    REQUIRE(fixture.job.start().has_value());
    REQUIRE(fixture.ended().outcome == ScanOutcome::completed);
    fixture.script.names = {"New", "Another"};
    fixture.script.hold_final_read = true;
    REQUIRE(fixture.job.start().has_value());
    fixture.script.final_reading.acquire();
    const auto partial = fixture.job.status();
    fixture.job.request_stop();
    fixture.job.request_stop();
    fixture.script.may_read.release();
    CHECK(partial.running);
    CHECK(partial.generation == 2);
    CHECK(partial.asked == 1);
    REQUIRE(partial.band.size() == 2);
    CHECK(partial.band[0].channels == 2);
    CHECK_FALSE(partial.band[1].channels);
    CHECK(partial.preview == std::vector<std::string>{"New", "Another"});
    const auto cancelled = fixture.ended();
    CHECK(cancelled.outcome == ScanOutcome::interrupted);
    CHECK(cancelled.generation == 2);
    CHECK(cancelled.band == partial.band);
    CHECK(cancelled.preview == partial.preview);
    CHECK(fixture.persistence.saves == 1);
    CHECK(fixture.lineup.services().front().service.name == "Original");
    fixture.script.hold_final_read = false;
    REQUIRE(fixture.job.start().has_value());
    const auto resumed = fixture.ended();
    CHECK(resumed.outcome == ScanOutcome::completed);
    CHECK(resumed.generation == 3);
    CHECK(resumed.resumed_from == 1);
    REQUIRE(resumed.band.size() == 2);
    CHECK(resumed.band[0].channels == 2);
    CHECK(resumed.band[1].channels == 2);
    CHECK(resumed.preview == partial.preview);
    CHECK(fixture.persistence.saves == 2);
}

TEST_CASE("A stop after the commit claim returns without waiting for storage and cannot undo it", "[application][scan][job][band]")
{
    Fixture fixture;
    fixture.persistence.hold_save = true;
    REQUIRE(fixture.job.start().has_value());
    const bool entered = fixture.persistence.saving.try_acquire_for(2s);
    if (!entered) { fixture.persistence.may_save.release(); }
    REQUIRE(entered);
    auto cancellation = std::async(std::launch::async, [&] { fixture.job.request_stop(); });
    const bool immediate = cancellation.wait_for(500ms) == std::future_status::ready;
    fixture.persistence.may_save.release();
    cancellation.get();
    CHECK(immediate);
    CHECK(fixture.ended().outcome == ScanOutcome::completed);
    CHECK(fixture.persistence.saves == 1);
    CHECK(fixture.lineup.services().size() == 2);
    fixture.job.request_stop();
    CHECK(fixture.job.status().outcome == ScanOutcome::completed);
}

TEST_CASE("The preview keeps the first twelve distinct nonempty bounded UTF-8 names", "[application][scan][job][band]")
{
    Fixture fixture;
    const std::string long_name = std::string(127, 'a') + "\xC3\xA8";
    fixture.script.names = {"", "First", "First", long_name};
    for (int at = 0; at < 20; ++at) { fixture.script.names.push_back("Name " + std::to_string(at)); }
    REQUIRE(fixture.job.start().has_value());
    const auto status = fixture.ended();
    REQUIRE(status.preview.size() == 12);
    CHECK(status.preview[0] == "First");
    CHECK(status.preview[1] == std::string(127, 'a'));
    CHECK(status.preview[2] == "Name 0");
    CHECK(status.preview.back() == "Name 9");
    REQUIRE(status.band.size() == 2);
    CHECK(status.band[0].channels == fixture.script.names.size());
    CHECK(status.band[1].channels == fixture.script.names.size());
}

namespace {
class DiscoveringBandTuner final : public Tuner, public CarrierDiscovery {
public:
    std::expected<void, TunerError> tune(const qvn::domain::Multiplex& carrier) override { frequency_ = carrier.frequency().hertz(); return {}; }
    std::expected<std::vector<ScannedService>, TunerError> read_services() override { return std::vector<ScannedService>{}; }
    std::shared_ptr<const qvn::domain::Multiplex> actual_carrier() const override { return nullptr; }
    std::vector<std::shared_ptr<const qvn::domain::Multiplex>> discovered_carriers() const override
    {
        std::vector<std::shared_ptr<const qvn::domain::Multiplex>> result;
        if (frequency_ == 498000000) {
            for (std::uint64_t at = 0; at < 70; ++at) {
                result.push_back(std::make_shared<TerrestrialMultiplex>(*Frequency::from_hertz(600000000 + at * 1000000), 8000000, std::nullopt));
            }
        }
        return result;
    }
private:
    std::uint64_t frequency_ = 0;
};
}

TEST_CASE("Discovered band entries append in order and stop at plan plus sixty-four", "[application][scan][job][band]")
{
    ChannelNumbering numbering;
    ScanUseCase scan(numbering, [] {});
    MultiplexSharing sharing(1, 200ms);
    Lineup lineup;
    RecordingPersistence persistence;
    RecordingTelemetry telemetry;
    ScanJob job(scan, sharing, lineup, persistence, telemetry, two_carriers(), [](std::size_t) { return std::make_unique<DiscoveringBandTuner>(); });
    REQUIRE(job.start().has_value());
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (job.status().running && std::chrono::steady_clock::now() < deadline) { std::this_thread::sleep_for(1ms); }
    const auto status = job.status();
    REQUIRE_FALSE(status.running);
    REQUIRE(status.band.size() == 66);
    CHECK(status.total == status.band.size());
    CHECK(status.asked == status.total);
    CHECK(status.outcome == ScanOutcome::nothing_found);
    REQUIRE(telemetry.notices.size() == 1);
    CHECK(telemetry.notices[0].site == "scan.discovery");
    for (std::size_t at = 2; at < status.band.size(); ++at) {
        CHECK(status.band[at].frequency.hertz() == 600000000 + (at - 2) * 1000000);
        CHECK(status.band[at].channels == 0);
    }
}

TEST_CASE("Scan generations advance only after the durable start reservation", "[application][scan][job][generation]")
{
    Fixture fixture(two_carriers(), std::chrono::steady_clock::now, 41);
    CHECK(fixture.job.status().generation == 41);
    fixture.persistence.fail_begin = true;
    const auto refused = fixture.job.start();
    REQUIRE_FALSE(refused);
    CHECK(refused.error() == ScanStartError::persistence_refused);
    CHECK(fixture.job.status().generation == 41);
    CHECK(fixture.job.status().start_refusal == ScanStartError::persistence_refused);
    CHECK(fixture.script.tunes == 0);
    fixture.persistence.fail_begin = false;
    REQUIRE(fixture.job.start());
    CHECK(fixture.ended().generation == 42);
    CHECK_FALSE(fixture.job.status().start_refusal);
    REQUIRE(fixture.job.start());
    CHECK(fixture.ended().generation == 43);
    CHECK(fixture.persistence.initial_mapping.size() == 2);
}

TEST_CASE("An exhausted scan generation never starts a tuner or wraps", "[application][scan][job][generation]")
{
    const auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    Fixture fixture(two_carriers(), std::chrono::steady_clock::now, maximum);
    const auto refused = fixture.job.start();
    REQUIRE_FALSE(refused);
    CHECK(refused.error() == ScanStartError::generation_exhausted);
    CHECK(fixture.job.status().generation == maximum);
    CHECK(fixture.script.tunes == 0);
    CHECK(fixture.sharing.lease<ViewerClaim>(key(498'000'000)).has_value());
}
