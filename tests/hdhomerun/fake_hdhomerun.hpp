#pragma once

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "delivery/hdhomerun_discovery_responder.hpp"
#include "delivery/udp_socket.hpp"
#include "hdhomerun_wire_fixture.hpp"

namespace qvn::testing {

/// @brief A local HDHomeRun protocol peer, with a real discovery and scripted control/transport.
class FakeHdHomeRun final {
public:
    using Bytes = HdHomeRunWireFixture::Bytes;
    using Command = std::pair<std::string, std::string>;
    static constexpr auto address = "127.0.0.2";
    static constexpr std::uint16_t port = 65001;

    FakeHdHomeRun()
    {
        listener_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener_ == invalid) {
            return;
        }
        const auto local = delivery::UdpSocket::address(address, port);
        if (!local || ::bind(listener_, reinterpret_cast<const sockaddr*>(&*local), sizeof(*local)) != 0 || ::listen(listener_, 4) != 0) {
            return;
        }
        if (!discovery_.start(address, port)) {
            return;
        }
        ready_ = true;
        controls_ = std::jthread([this](std::stop_token stop) { control_until(stop); });
        video_ = std::jthread([this](std::stop_token stop) { video_until(stop); });
    }

    ~FakeHdHomeRun()
    {
        controls_.request_stop();
        video_.request_stop();
        if (controls_.joinable()) {
            controls_.join();
        }
        if (video_.joinable()) {
            video_.join();
        }
        close(listener_);
        discovery_.stop();
    }

    FakeHdHomeRun(const FakeHdHomeRun&) = delete;
    FakeHdHomeRun& operator=(const FakeHdHomeRun&) = delete;

    [[nodiscard]] bool ready() const noexcept { return ready_; }

    void busy(bool value) { busy_ = value; }
    void omit_lock(bool value) { omit_lock_ = value; }

    [[nodiscard]] std::vector<Command> commands()
    {
        const std::scoped_lock lock(mutex_);
        return commands_;
    }

private:
#if defined(_WIN32)
    using Socket = SOCKET;
    static constexpr Socket invalid = INVALID_SOCKET;
#else
    using Socket = int;
    static constexpr Socket invalid = -1;
#endif

    void close(Socket socket) const noexcept
    {
        if (socket == invalid) {
            return;
        }
#if defined(_WIN32)
        ::closesocket(socket);
#else
        ::close(socket);
#endif
    }

    [[nodiscard]] bool readable(Socket socket) const
    {
        if (socket == invalid) {
            return false;
        }
#if !defined(_WIN32)
        if (socket >= FD_SETSIZE) {
            return false;
        }
#endif
        fd_set set;
        FD_ZERO(&set);
        FD_SET(socket, &set);
        timeval wait{0, 20'000};
#if defined(_WIN32)
        constexpr int nfds = 0;
#else
        const int nfds = socket + 1;
#endif
        return ::select(nfds, &set, nullptr, nullptr, &wait) > 0;
    }

    [[nodiscard]] bool read(Socket socket, std::span<std::uint8_t> bytes, std::stop_token stop)
    {
        while (!bytes.empty() && !stop.stop_requested()) {
            if (!readable(socket)) {
                continue;
            }
#if defined(_WIN32)
            const auto count = ::recv(socket, reinterpret_cast<char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
#else
            const auto count = ::recv(socket, bytes.data(), bytes.size(), 0);
#endif
            if (count <= 0) {
                return false;
            }
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        return bytes.empty();
    }

    [[nodiscard]] bool send(Socket socket, std::span<const std::uint8_t> bytes)
    {
        while (!bytes.empty()) {
#if defined(_WIN32)
            const auto count = ::send(socket, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
#elif defined(MSG_NOSIGNAL)
            const auto count = ::send(socket, bytes.data(), bytes.size(), MSG_NOSIGNAL);
#else
            const int enabled = 1;
            ::setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
            const auto count = ::send(socket, bytes.data(), bytes.size(), 0);
#endif
            if (count <= 0) {
                return false;
            }
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        return true;
    }

    [[nodiscard]] std::optional<Command> request(Socket socket, std::stop_token stop)
    {
        std::array<std::uint8_t, 4> header{};
        if (!read(socket, header, stop) || header[0] != 0 || header[1] != 4) {
            return std::nullopt;
        }
        const std::size_t length = std::size_t(header[2]) * 256 + header[3];
        if (length > 1452) {
            return std::nullopt;
        }
        Bytes tail(length + 4);
        if (!read(socket, tail, stop)) {
            return std::nullopt;
        }
        Bytes frame(header.begin(), header.end());
        frame.insert(frame.end(), tail.begin(), tail.end());
        const auto expected = wire_.checksum(std::span(frame).first(4 + length));
        const std::uint32_t actual = std::uint32_t(tail[length]) | (std::uint32_t(tail[length + 1]) << 8)
            | (std::uint32_t(tail[length + 2]) << 16) | (std::uint32_t(tail[length + 3]) << 24);
        if (expected != actual) {
            return std::nullopt;
        }
        auto payload = std::span(tail).first(length);
        Command command;
        while (payload.size() >= 2) {
            const auto tag = payload[0];
            const std::size_t count = payload[1];
            if (count > payload.size() - 2 || (count & 0x80) != 0) {
                return std::nullopt;
            }
            const auto value = payload.subspan(2, count);
            if ((tag == 3 || tag == 4) && !value.empty() && value.back() == 0) {
                auto& target = tag == 3 ? command.first : command.second;
                target.assign(reinterpret_cast<const char*>(value.data()), value.size() - 1);
            }
            payload = payload.subspan(2 + count);
        }
        return command.first.empty() ? std::nullopt : std::optional<Command>(std::move(command));
    }

    [[nodiscard]] Bytes response(const Command& command)
    {
        const auto& [name, value] = command;
        {
            const std::scoped_lock lock(mutex_);
            commands_.emplace_back(name, name.ends_with("/lockkey") && value != "none" ? "<held>" : value);
        }
        Bytes payload;
        wire_.text(payload, 3, name);
        if (busy_ && name.ends_with("/lockkey") && value != "none") {
            wire_.text(payload, 5, "busy");
        } else if (name.ends_with("/status")) {
            wire_.text(payload, 4, omit_lock_ ? "ch=auto:546000000 ss=0 snq=0 seq=0" : "ch=auto:546000000 lock=t8t ss=70 snq=65 seq=100 bps=1000000 pps=500");
        } else {
            if (name.ends_with("/target")) {
                unsigned port_number = 0;
                const auto colon = value.rfind(':');
                if (colon != std::string::npos) {
                    const auto parsed = std::from_chars(value.data() + colon + 1, value.data() + value.size(), port_number);
                    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || port_number > 65535) {
                        port_number = 0;
                    }
                }
                target_ = static_cast<std::uint16_t>(port_number);
            }
            wire_.text(payload, 4, value.empty() ? "none" : value);
        }
        return wire_.frame(5, payload);
    }

    void control_until(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            if (!readable(listener_)) {
                continue;
            }
            const auto peer = ::accept(listener_, nullptr, nullptr);
            if (peer == invalid) {
                continue;
            }
            while (!stop.stop_requested()) {
                const auto command = request(peer, stop);
                if (!command || !send(peer, response(*command))) {
                    break;
                }
            }
            close(peer);
        }
    }

    void video_until(std::stop_token stop)
    {
        constexpr std::size_t packet = 188;
        Bytes bytes(packet * 7, 0xff);
        for (std::size_t at = 0; at < bytes.size(); at += packet) {
            bytes[at] = 0x47;
            bytes[at + 1] = 0x1f;
            bytes[at + 2] = 0xff;
            bytes[at + 3] = 0x10;
        }
        while (!stop.stop_requested()) {
            const auto port_number = target_.load();
            if (port_number != 0) {
                const auto destination = delivery::UdpSocket::address("127.0.0.1", port_number);
                if (destination) {
                    video_socket_.send(bytes, *destination);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    HdHomeRunWireFixture wire_;
    delivery::UdpSocket video_socket_;
    delivery::HdHomeRunDiscoveryResponder discovery_{delivery::HdHomeRunDiscovery(0x10AB12C5, 2), 5004,
        std::make_shared<spdlog::logger>("fake")};
    Socket listener_ = invalid;
    std::atomic<bool> busy_{false};
    std::atomic<bool> omit_lock_{false};
    std::atomic<std::uint16_t> target_{0};
    bool ready_ = false;
    std::mutex mutex_;
    std::vector<Command> commands_;
    std::jthread controls_;
    std::jthread video_;
};

} // namespace qvn::testing
