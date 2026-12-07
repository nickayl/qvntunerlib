#include <chrono>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "adapters/usbhost/usbhost_session.hpp"

using namespace qvn;
using namespace std::chrono_literals;

TEST_CASE("An USB bridge refuses an unsupported carrier without opening a socket")
{
    adapters::UsbHostSession bridge("not a socket", 0, 10ms);
    const auto frequency = *domain::Frequency::from_hertz(546'000'000);
    const auto width = bridge.start(domain::TerrestrialMultiplex(frequency, 9'000'000, std::nullopt));
    const auto cable = bridge.start(domain::CableMultiplex(frequency, 6'900'000));
    REQUIRE_FALSE(width);
    REQUIRE_FALSE(cable);
    CHECK(width.error() == application::TunerError::failed);
    CHECK(cable.error() == application::TunerError::failed);
}

TEST_CASE("An absent bridge cannot be reported as a tuned USB device")
{
    adapters::UsbHostSession bridge(std::string(4096, 'x'), 0, 10ms);
    CHECK_FALSE(bridge.device());
    const auto tuned = bridge.start(domain::TerrestrialMultiplex(*domain::Frequency::from_hertz(546'000'000), 8'000'000, std::nullopt));
    REQUIRE_FALSE(tuned);
    CHECK(tuned.error() == application::TunerError::gone);
}

#include <array>
#include <atomic>
#include <thread>
#include "fake_bridge.hpp"

namespace {

constexpr std::string_view greeting = "{\"ok\":true,\"protocol\":2,\"server\":\"qvnusbdvb\",\"extension\":true}\n";

}

TEST_CASE("The USB bridge version two sends a split packet without losing its boundaries")
{
    testing::FakeBridge peer;
    REQUIRE(peer.listening());
    std::array<std::string, 4> commands;
    peer.run([&](testing::FakeBridge& fake) {
        const auto control = fake.accept();
        commands[0] = fake.line(control);
        fake.send(control, greeting.substr(0, 15));
        fake.send(control, greeting.substr(15));
        commands[1] = fake.line(control);
        fake.send(control, "{\"id\":1,\"ok\":true}\n");
        commands[2] = fake.line(control);
        fake.send(control, "{\"event\":\"state\",\"state\":\"locked\"}\n{\"id\":2,\"ok\":true,\"state\":\"locked\"}\n");
        const auto stream = fake.accept();
        commands[3] = fake.line(stream);
        std::string packet(188, 'x');
        packet[0] = 0x47;
        fake.send(stream, std::string(greeting) + packet.substr(0, 82));
        std::this_thread::sleep_for(30ms);
        fake.send(stream, packet.substr(82) + packet);
        std::this_thread::sleep_for(50ms);
        fake.close(stream);
        fake.close(control);
    });
    adapters::UsbHostSession bridge(peer.path(), 0, 1s);
    const auto carrier = domain::TerrestrialMultiplex(*domain::Frequency::from_hertz(546'000'000), 8'000'000, *domain::Plp::from(7));
    REQUIRE(bridge.start(carrier));
    std::vector<std::uint8_t> data;
    const auto until = std::chrono::steady_clock::now() + 1s;
    while (data.size() < 376 && std::chrono::steady_clock::now() < until) {
        const auto batch = bridge.packets();
        data.insert(data.end(), batch.begin(), batch.end());
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(data.size() == 376);
    CHECK(data[0] == 0x47);
    CHECK(data[188] == 0x47);
    peer.join();
    CHECK(commands[0].find("\"protocol\":2") != std::string::npos);
    CHECK(commands[1].find("\"delivery_system\":\"DVBT2\"") != std::string::npos);
    CHECK(commands[1].find("\"plp\":7") != std::string::npos);
    CHECK(commands[2].find("\"command\":\"status\"") != std::string::npos);
    CHECK(commands[3].find("\"role\":\"stream\"") != std::string::npos);
    const auto lost = bridge.signal();
    REQUIRE_FALSE(lost);
    CHECK(lost.error() == application::TunerError::gone);
}

TEST_CASE("The USB bridge will not use a peer with the wrong protocol version")
{
    testing::FakeBridge peer;
    REQUIRE(peer.listening());
    peer.run([](testing::FakeBridge& fake) {
        const auto control = fake.accept();
        static_cast<void>(fake.line(control));
        fake.send(control, "{\"ok\":false,\"protocol\":1,\"error\":\"protocol.unsupported\"}\n");
        fake.close(control);
    });
    adapters::UsbHostSession bridge(peer.path(), 0, 10ms);
    const auto tuned = bridge.start(domain::TerrestrialMultiplex(*domain::Frequency::from_hertz(546'000'000), 8'000'000, std::nullopt));
    REQUIRE_FALSE(tuned);
    CHECK(tuned.error() == application::TunerError::failed);
    peer.join();
}

TEST_CASE("A USB bridge stream closure ends reception for each documented reason")
{
    for (const std::string_view reason : {"client_left", "slow_consumer", "unexpected_data"}) {
        testing::FakeBridge peer;
        REQUIRE(peer.listening());
        peer.run([&](testing::FakeBridge& fake) {
            const auto control = fake.accept();
            static_cast<void>(fake.line(control));
            fake.send(control, greeting);
            static_cast<void>(fake.line(control));
            fake.send(control, "{\"id\":1,\"ok\":true}\n");
            static_cast<void>(fake.line(control));
            fake.send(control, "{\"id\":2,\"ok\":true,\"state\":\"locked\"}\n");
            const auto stream = fake.accept();
            static_cast<void>(fake.line(stream));
            fake.send(stream, greeting);
            fake.send(control, "{\"event\":\"stream.closed\",\"reason\":\"" + std::string(reason) + "\"}\n");
            static_cast<void>(fake.line(control));
            fake.send(control, "{\"id\":3,\"ok\":true,\"state\":\"locked\"}\n");
            fake.close(stream);
            fake.close(control);
        });
        adapters::UsbHostSession bridge(peer.path(), 0, 10ms);
        const auto carrier = domain::TerrestrialMultiplex(*domain::Frequency::from_hertz(546'000'000), 8'000'000, std::nullopt);
        REQUIRE(bridge.start(carrier));
        const auto lost = bridge.signal();
        REQUIRE_FALSE(lost);
        CHECK(lost.error() == application::TunerError::gone);
        peer.join();
    }
}

TEST_CASE("A second-generation USB tune without a pipe does not inherit the previous pipe")
{
    testing::FakeBridge peer;
    REQUIRE(peer.listening());
    std::array<std::string, 2> requests;
    peer.run([&](testing::FakeBridge& fake) {
        for (std::size_t index = 0; index < requests.size(); ++index) {
            const auto control = fake.accept();
            static_cast<void>(fake.line(control));
            fake.send(control, greeting);
            requests[index] = fake.line(control);
            fake.send(control, "{\"id\":1,\"ok\":true}\n");
            static_cast<void>(fake.line(control));
            fake.send(control, "{\"id\":2,\"ok\":true,\"state\":\"locked\"}\n");
            const auto stream = fake.accept();
            static_cast<void>(fake.line(stream));
            fake.send(stream, greeting);
            static_cast<void>(fake.line(control));
            fake.close(stream);
            fake.close(control);
        }
    });
    adapters::UsbHostSession bridge(peer.path(), 0, 500ms);
    const auto frequency = *domain::Frequency::from_hertz(546'000'000);
    REQUIRE(bridge.start(domain::TerrestrialMultiplex(frequency, 8'000'000, *domain::Plp::from(7))));
    bridge.stop();
    REQUIRE(bridge.start(domain::TerrestrialMultiplex(frequency, 8'000'000, std::nullopt, domain::TerrestrialGeneration::second)));
    bridge.stop();
    peer.join();
    CHECK(requests[0].find("\"plp\":7") != std::string::npos);
    CHECK(requests[1].find("\"plp\"") == std::string::npos);
    CHECK(requests[1].find("\"delivery_system\":\"DVBT2\"") != std::string::npos);
}
