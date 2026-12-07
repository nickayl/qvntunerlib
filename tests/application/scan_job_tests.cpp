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
    std::vector<Channel> load() override { return {}; }
    void save(std::span<const Channel> channels) override
    {
        ++saves;
        if (fail) { throw std::runtime_error("storage refused"); }
        kept.assign(channels.begin(), channels.end());
    }

    int saves = 0;
    bool fail = false;
    std::vector<Channel> kept;
};

struct Fixture {
    Script script;
    ChannelNumbering numbering;
    ScanUseCase use_case{numbering, [] {}};
    MultiplexSharing sharing{1, std::chrono::milliseconds(200)};
    Lineup lineup;
    RecordingPersistence persistence;
    ScanJob job{use_case, sharing, lineup, persistence, two_carriers(),
        [this](std::size_t) { return std::make_unique<ScriptedTuner>(script); }};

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
    auto job = std::make_unique<ScanJob>(fixture.use_case, fixture.sharing, fixture.lineup, fixture.persistence, two_carriers(),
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
    CHECK(fixture.lineup.services().size() == 2);
    fixture.script.refusal = TunerError::gone;
    REQUIRE(fixture.job.start().has_value());
    CHECK(fixture.ended().outcome == ScanOutcome::interrupted);
    CHECK(fixture.persistence.saves == 1);
    CHECK(fixture.lineup.services().size() == 2);
    fixture.script.refusal.reset();
    fixture.script.silent = true;
    REQUIRE(fixture.job.start().has_value());
    CHECK(fixture.ended().outcome == ScanOutcome::nothing_found);
    CHECK(fixture.persistence.saves == 1);
    CHECK(fixture.lineup.services().size() == 2);
}
