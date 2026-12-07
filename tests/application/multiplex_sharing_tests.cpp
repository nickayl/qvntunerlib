#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "refusal.hpp"

#include "application/multiplex_sharing.hpp"

using namespace qvn::application;
using qvn::domain::Frequency;
using qvn::domain::Plp;

namespace {

MultiplexKey mux(std::uint64_t hertz, std::optional<Plp> plp = std::nullopt)
{
    return MultiplexKeyReader().read(qvn::domain::TerrestrialMultiplex(Frequency::from_hertz(hertz).value(), 8'000'000, plp));
}

} // namespace

TEST_CASE("Two viewers of one multiplex share one tuner", "[application][sharing]")
{
    MultiplexSharing sharing(2, std::chrono::milliseconds(200));

    const auto first = sharing.lease<ViewerClaim>(mux(546'000'000));
    const auto second = sharing.lease<ViewerClaim>(mux(546'000'000));

    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->tuner() == second->tuner());
    CHECK_FALSE(sharing.locked_to(1).has_value());
}

TEST_CASE("The same carrier on another pipe is another multiplex", "[application][sharing]")
{
    MultiplexSharing sharing(2, std::chrono::milliseconds(200));

    const auto base = sharing.lease<ViewerClaim>(mux(546'000'000, Plp::from(0).value()));
    const auto other = sharing.lease<ViewerClaim>(mux(546'000'000, Plp::from(1).value()));

    REQUIRE(base.has_value());
    REQUIRE(other.has_value());
    CHECK(base->tuner() != other->tuner());
}

TEST_CASE("A viewer is refused when every tuner is locked elsewhere, and keeps no share", "[application][sharing]")
{
    MultiplexSharing sharing(1, std::chrono::milliseconds(200));
    const auto holder = sharing.lease<ViewerClaim>(mux(546'000'000));

    const auto refused = sharing.lease<ViewerClaim>(mux(522'000'000));

    REQUIRE_FALSE(refused.has_value());
    CHECK(refusal_of(refused) == LeaseError::tuner_busy);
    CHECK(code_of(refused.error()) == "tuner.busy");
    CHECK(sharing.locked_to(0) == mux(546'000'000));
    CHECK_FALSE(holder->revoked());
}

TEST_CASE("A recording takes the tuner viewers hold, and every one of them is told", "[application][sharing]")
{
    MultiplexSharing sharing(1, std::chrono::milliseconds(200));
    const auto first = sharing.lease<ViewerClaim>(mux(546'000'000));
    const auto second = sharing.lease<ViewerClaim>(mux(546'000'000));

    const auto recording = sharing.lease<RecordingClaim>(mux(522'000'000));

    REQUIRE(recording.has_value());
    CHECK(first->revoked());
    CHECK(second->revoked());
    CHECK_FALSE(recording->revoked());
    CHECK(sharing.locked_to(0) == mux(522'000'000));
}

TEST_CASE("A recording never takes a tuner another recording holds", "[application][sharing]")
{
    MultiplexSharing sharing(1, std::chrono::milliseconds(200));
    const auto running = sharing.lease<RecordingClaim>(mux(546'000'000));
    const auto watching = sharing.lease<ViewerClaim>(mux(546'000'000));

    const auto refused = sharing.lease<RecordingClaim>(mux(522'000'000));

    REQUIRE_FALSE(refused.has_value());
    CHECK_FALSE(running->revoked());
    CHECK_FALSE(watching->revoked());
}

TEST_CASE("A revoked viewer that leaves late does not free the recording's tuner", "[application][sharing]")
{
    MultiplexSharing sharing(1, std::chrono::milliseconds(200));
    auto viewer = std::make_optional(sharing.lease<ViewerClaim>(mux(546'000'000)).value());
    const auto recording = sharing.lease<RecordingClaim>(mux(522'000'000));

    viewer.reset();

    CHECK(sharing.locked_to(0) == mux(522'000'000));
    CHECK_FALSE(sharing.lease<ViewerClaim>(mux(546'000'000)).has_value());
}

TEST_CASE("The tuner is free once its last holder leaves, in any order", "[application][sharing]")
{
    MultiplexSharing sharing(1, std::chrono::milliseconds(200));
    auto first = std::make_optional(sharing.lease<ViewerClaim>(mux(546'000'000)).value());
    auto second = std::make_optional(sharing.lease<ViewerClaim>(mux(546'000'000)).value());

    first.reset();
    CHECK(sharing.locked_to(0).has_value());
    second.reset();

    CHECK_FALSE(sharing.locked_to(0).has_value());
    CHECK(sharing.lease<ViewerClaim>(mux(522'000'000)).has_value());
}

TEST_CASE("A moved lease releases once", "[application][sharing]")
{
    MultiplexSharing sharing(1, std::chrono::milliseconds(200));
    {
        auto lease = sharing.lease<ViewerClaim>(mux(546'000'000)).value();
        auto moved = std::move(lease);
        auto other = sharing.lease<ViewerClaim>(mux(546'000'000)).value();
        other = std::move(moved);
        CHECK(sharing.locked_to(0).has_value());
    }

    CHECK_FALSE(sharing.locked_to(0).has_value());
}

TEST_CASE("No tuner leases nothing", "[application][sharing]")
{
    MultiplexSharing sharing(0, std::chrono::milliseconds(200));

    CHECK(refusal_of(sharing.lease<ViewerClaim>(mux(546'000'000))) == LeaseError::tuner_busy);
    CHECK(refusal_of(sharing.lease<RecordingClaim>(mux(546'000'000))) == LeaseError::tuner_busy);
    CHECK_FALSE(sharing.locked_to(0).has_value());
}

TEST_CASE("Many threads leasing and leaving leave every tuner free", "[application][sharing]")
{
    MultiplexSharing sharing(2, std::chrono::milliseconds(200));
    {
        std::vector<std::jthread> workers;
        for (int worker = 0; worker < 8; ++worker) {
            workers.emplace_back([&sharing, worker] {
                for (int round = 0; round < 2000; ++round) {
                    const auto key = mux(498'000'000 + 8'000'000 * static_cast<std::uint64_t>((worker + round) % 3));
                    if (worker % 4 == 0) {
                        auto lease = sharing.lease<RecordingClaim>(key);
                    } else {
                        auto lease = sharing.lease<ViewerClaim>(key);
                    }
                }
            });
        }
    }

    CHECK_FALSE(sharing.locked_to(0).has_value());
    CHECK_FALSE(sharing.locked_to(1).has_value());
}
TEST_CASE("One satellite frequency on two polarisations is two multiplexes", "[application][sharing]")
{
    using qvn::domain::Polarisation;
    using qvn::domain::SatelliteMultiplex;
    const auto transponder = Frequency::from_hertz(11'766'000'000).value();
    const auto horizontal = MultiplexKeyReader().read(SatelliteMultiplex(transponder, Polarisation::horizontal, 29'900'000, true));
    const auto vertical = MultiplexKeyReader().read(SatelliteMultiplex(transponder, Polarisation::vertical, 29'900'000, true));
    MultiplexSharing sharing(1, std::chrono::milliseconds(200));

    const auto first = sharing.lease<ViewerClaim>(horizontal);

    REQUIRE(first.has_value());
    CHECK(horizontal != vertical);
    CHECK_FALSE(sharing.lease<ViewerClaim>(vertical).has_value());
    CHECK(sharing.lease<ViewerClaim>(horizontal).has_value());
}
TEST_CASE("A recording waits for a revoked scan to close before holding its tuner", "[application][sharing][recordings]")
{
    using namespace std::chrono_literals;
    MultiplexSharing sharing(1, 500ms);
    auto scan = std::make_optional(sharing.reserve().value());
    std::atomic<bool> acquired{false};
    std::atomic<bool> finished{false};
    std::jthread recording([&] {
        const auto held = sharing.lease<RecordingClaim>(mux(546'000'000));
        acquired = held.has_value();
        finished = true;
        while (held && acquired) {
            std::this_thread::yield();
        }
    });
    const auto until = std::chrono::steady_clock::now() + 100ms;
    while (!scan->revoked() && std::chrono::steady_clock::now() < until) {
        std::this_thread::yield();
    }
    CHECK(scan->revoked());
    CHECK_FALSE(finished);
    CHECK_FALSE(sharing.locked_to(0));
    CHECK_FALSE(sharing.reserve());
    scan.reset();
    const auto handoff = std::chrono::steady_clock::now() + 1s;
    while (!finished && std::chrono::steady_clock::now() < handoff) {
        std::this_thread::yield();
    }
    CHECK(finished);
    CHECK(acquired);
    CHECK(sharing.locked_to(0) == mux(546'000'000));
    acquired = false;
    recording.join();
}

TEST_CASE("A scan that closes too late is never retuned underneath", "[application][sharing][recordings]")
{
    using namespace std::chrono_literals;
    MultiplexSharing sharing(1, 20ms);
    auto scan = sharing.reserve();
    REQUIRE(scan);
    const auto recording = sharing.lease<RecordingClaim>(mux(546'000'000));
    REQUIRE_FALSE(recording);
    CHECK(recording.error() == LeaseError::tuner_busy);
    CHECK(scan->revoked());
    CHECK_FALSE(sharing.locked_to(0));
}
