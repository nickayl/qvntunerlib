#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace qvn::testing {

/// @brief A raw HTTP peer confined to a frontend's ephemeral loopback port.
class LoopbackHttpPeer final {
public:
    explicit LoopbackHttpPeer(std::uint16_t port, int receive_buffer = 0)
    {
#if defined(_WIN32)
        WSADATA data{};
        ready_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        if (!ready_) {
            return;
        }
#endif
        socket_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (socket_ == invalid) {
            return;
        }
        if (receive_buffer > 0) {
#if defined(_WIN32)
            ::setsockopt(socket_, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receive_buffer), sizeof(receive_buffer));
#else
            ::setsockopt(socket_, SOL_SOCKET, SO_RCVBUF, &receive_buffer, sizeof(receive_buffer));
#endif
        }
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        connected_ = ::connect(socket_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    }

    ~LoopbackHttpPeer()
    {
        if (socket_ != invalid) {
#if defined(_WIN32)
            ::closesocket(socket_);
#else
            ::close(socket_);
#endif
        }
#if defined(_WIN32)
        if (ready_) {
            WSACleanup();
        }
#endif
    }

    LoopbackHttpPeer(const LoopbackHttpPeer&) = delete;
    LoopbackHttpPeer& operator=(const LoopbackHttpPeer&) = delete;

    [[nodiscard]] bool connected() const noexcept { return connected_; }
    [[nodiscard]] bool closed() const noexcept { return closed_; }

    /// @brief Sends a bounded fixture request.
    [[nodiscard]] bool send(std::string_view bytes)
    {
        while (!bytes.empty()) {
#if defined(_WIN32)
            const auto sent = ::send(socket_, bytes.data(), static_cast<int>(bytes.size()), 0);
#elif defined(MSG_NOSIGNAL)
            const auto sent = ::send(socket_, bytes.data(), bytes.size(), MSG_NOSIGNAL);
#else
            const int enabled = 1;
            if (::setsockopt(socket_, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0) {
                return false;
            }
            const auto sent = ::send(socket_, bytes.data(), bytes.size(), 0);
#endif
            if (sent <= 0) {
                return false;
            }
            bytes.remove_prefix(static_cast<std::size_t>(sent));
        }
        return true;
    }

    /// @brief Reads the answer until closure, timeout or the fixture byte bound.
    [[nodiscard]] std::string read(std::chrono::milliseconds wait)
    {
        const auto deadline = std::chrono::steady_clock::now() + wait;
        std::string response;
        while (response.size() < 1024 * 1024 && std::chrono::steady_clock::now() < deadline) {
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (left <= 0) {
                break;
            }
            timeval timeout{static_cast<long>(left / 1'000'000), static_cast<long>(left % 1'000'000)};
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(socket_, &readable);
#if defined(_WIN32)
            constexpr int nfds = 0;
#else
            const int nfds = socket_ + 1;
#endif
            if (::select(nfds, &readable, nullptr, nullptr, &timeout) <= 0) {
                break;
            }
            std::array<char, 8192> chunk{};
#if defined(_WIN32)
            const int count = ::recv(socket_, chunk.data(), static_cast<int>(chunk.size()), 0);
#else
            const auto count = ::recv(socket_, chunk.data(), chunk.size(), 0);
#endif
            if (count <= 0) {
                closed_ = true;
                break;
            }
            response.append(chunk.data(), static_cast<std::size_t>(count));
        }
        return response;
    }

private:
#if defined(_WIN32)
    using Handle = SOCKET;
    static constexpr Handle invalid = INVALID_SOCKET;
    bool ready_ = false;
#else
    using Handle = int;
    static constexpr Handle invalid = -1;
#endif
    Handle socket_ = invalid;
    bool connected_ = false;
    bool closed_ = false;
};

} // namespace qvn::testing
