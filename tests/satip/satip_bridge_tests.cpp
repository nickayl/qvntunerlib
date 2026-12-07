#include <limits>
#include <catch2/catch_test_macros.hpp>
#include "adapters/satip/satip_bridge.hpp"
#include "adapters/native_signal_wire.hpp"
#include "adapters/native_handle.hpp"
#include "adapters/bounded_diagnostic.hpp"

using namespace qvn::adapters;

TEST_CASE("The SAT>IP C ABI rejects incomplete handles and validates the shared signal representation", "[satip][bridge]")
{
    SatIpBridge bridge;
    CHECK(bridge.client_create({nullptr, 1}, 0, 1) == nullptr);
    CHECK(bridge.client_create({"x", 1}, 0, 60001) == nullptr);
    CHECK(bridge.diagnostic(nullptr, nullptr) == "bridge.invalid_request");
    CHECK(bridge.client_create({"x", 1}, 1, 1) == nullptr);
    CHECK(bridge.client_create({"x", 1}, (std::numeric_limits<std::uint64_t>::max)(), 1) == nullptr);
    CHECK(bridge.client_present(nullptr) == QVN_SI_GONE);
    CHECK(bridge.client_start(nullptr, nullptr) == QVN_SI_FAILED);
    CHECK(bridge.client_packets(nullptr, nullptr, nullptr) == QVN_SI_FAILED);
    CHECK(bridge.client_signal(nullptr, nullptr) == QVN_SI_FAILED);
    CHECK(bridge.server_create({}, 1) == nullptr);
    CHECK(bridge.server_start(nullptr, {"127.0.0.1", 9}, 0, nullptr) == QVN_SI_FAILED);
    bridge.client_stop(nullptr);
    bridge.client_destroy(nullptr);
    bridge.server_stop(nullptr);
    bridge.server_destroy(nullptr);

    NativeHandle<qvn_si_client, &SatIpBridge::client_destroy> invalid(bridge, bridge.client_create({"invalid", 7}, 0, 1));
    REQUIRE(invalid);
    const qvn_native_carrier malformed{};
    CHECK(bridge.client_start(invalid.get(), &malformed) == QVN_SI_INVALID_REQUEST);
    CHECK(bridge.diagnostic(invalid.get(), nullptr) == "frequency");
    std::array<char, 3> prefix{};
    CHECK(bridge.last_error(invalid.get(), nullptr, prefix.data(), prefix.size()) == 3);
    CHECK(std::string_view(prefix.data(), prefix.size()) == "fre");
    CHECK(bridge.diagnostic(nullptr, nullptr) == "bridge.no_diagnostic");

    BoundedDiagnostic<4> diagnostic;
    diagnostic.set("0123456789");
    CHECK(diagnostic.view() == "0123");
    CHECK(diagnostic.copy(nullptr, 0) == 4);
    diagnostic.set("ab\xe2\x82\xac");
    CHECK(diagnostic.view() == "ab");
    BoundedDiagnostic<5> complete;
    complete.set("ab\xe2\x82\xac" "x");
    CHECK(complete.view() == "ab\xe2\x82\xac");
    diagnostic.clear();
    CHECK(diagnostic.view().empty());
    CHECK(NativeDiagnosticText().safe("rtsp://user:secret@host") == "bridge.foreign_diagnostic");

    qvn::application::SignalBoard board(1);
    const qvn::application::SignalReadings& role = board;
    CHECK(role.tuners() == 1);
    CHECK_FALSE(role.read(0));
    CHECK_FALSE(role.read(1));
    const auto original = qvn::application::SignalReading{true,
        qvn::application::SignalMeasure{-3500, qvn::application::SignalUnit::millidecibel}, std::nullopt,
        qvn::application::SignalMeasure{73, qvn::application::SignalUnit::percent}};
    board.publish(0, original);
    auto wire = SignalWire().write(*role.read(0));
    const auto result = SignalWire().read(wire);
    CHECK(result.locked);
    REQUIRE(result.strength);
    CHECK(result.strength->value == -3500);
    CHECK(result.strength->unit == qvn::application::SignalUnit::millidecibel);
    CHECK_FALSE(result.noise_ratio);
    REQUIRE(result.quality);
    CHECK(result.quality->value == 73);
    wire.quality.unit = 42;
    CHECK_FALSE(SignalWire().read(wire).quality);
    board.clear(0);
    CHECK_FALSE(role.read(0));
}
