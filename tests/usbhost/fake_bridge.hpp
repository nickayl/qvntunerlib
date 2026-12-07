#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#if defined(_WIN32)
#include <winsock2.h>
#include <afunix.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace qvn::testing {

/// @brief A scripted local peer using the real bridge transport.
class FakeBridge final {
public:
#if defined(_WIN32)
    using Socket = SOCKET;
    static constexpr Socket invalid = INVALID_SOCKET;
#else
    using Socket = int;
    static constexpr Socket invalid = -1;
#endif

    /// @brief Listens on a fresh temporary Unix socket.
    FakeBridge()
    {
#if defined(_WIN32)
        WSADATA data{};
        initialized_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        if (!initialized_) {
            return;
        }
#endif
        path_ = std::filesystem::temp_directory_path() / ("qvnb-" + std::to_string(std::random_device{}()) + ".sock");
        const auto text = path_.string();
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (text.size() >= sizeof(address.sun_path)) {
            return;
        }
        std::copy(text.begin(), text.end(), address.sun_path);
        listener_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
#if defined(_WIN32)
        const int size = sizeof(address);
#else
        const auto size = static_cast<socklen_t>(sizeof(address));
#endif
        listening_ = listener_ != invalid && ::bind(listener_, reinterpret_cast<const sockaddr*>(&address), size) == 0;
        if (listening_) {
            listening_ = ::listen(listener_, 2) == 0;
        }
    }

    ~FakeBridge()
    {
        if (worker_.joinable()) {
            worker_.join();
        }
        close(listener_);
        if (listening_) {
            std::error_code error;
            std::filesystem::remove(path_, error);
        }
#if defined(_WIN32)
        if (initialized_) {
            WSACleanup();
        }
#endif
    }

    FakeBridge(const FakeBridge&) = delete;
    FakeBridge& operator=(const FakeBridge&) = delete;

    [[nodiscard]] bool listening() const noexcept { return listening_; }
    [[nodiscard]] std::string path() const { return path_.string(); }

    template <typename Script>
    void run(Script script) { worker_ = std::jthread([this, script = std::move(script)] { script(*this); }); }

    void join() { worker_.join(); }

    [[nodiscard]] Socket accept()
    {
        return readable(listener_) ? ::accept(listener_, nullptr, nullptr) : invalid;
    }

    [[nodiscard]] std::string line(Socket socket)
    {
        std::string text;
        while (text.size() < 4096 && readable(socket)) {
            char byte{};
            if (::recv(socket, &byte, 1, 0) != 1) {
                break;
            }
            if (byte == '\n') {
                return text;
            }
            text += byte;
        }
        return {};
    }

    void send(Socket socket, std::string_view bytes)
    {
        if (socket == invalid) {
            return;
        }
        while (!bytes.empty()) {
#if defined(_WIN32)
            const auto count = ::send(socket, bytes.data(), static_cast<int>(bytes.size()), 0);
#elif defined(MSG_NOSIGNAL)
            const auto count = ::send(socket, bytes.data(), bytes.size(), MSG_NOSIGNAL);
#else
            const int enabled = 1;
            ::setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
            const auto count = ::send(socket, bytes.data(), bytes.size(), 0);
#endif
            if (count <= 0) {
                break;
            }
            bytes.remove_prefix(static_cast<std::size_t>(count));
        }
    }

    void close(Socket socket) noexcept
    {
        if (socket != invalid) {
#if defined(_WIN32)
            ::closesocket(socket);
#else
            ::close(socket);
#endif
        }
    }

private:
    [[nodiscard]] bool readable(Socket socket) const
    {
        if (socket == invalid) {
            return false;
        }
        fd_set set;
        FD_ZERO(&set);
        FD_SET(socket, &set);
        timeval timeout{2, 0};
#if defined(_WIN32)
        constexpr int count = 0;
#else
        const int count = socket + 1;
#endif
        return ::select(count, &set, nullptr, nullptr, &timeout) > 0;
    }

    std::filesystem::path path_;
    Socket listener_ = invalid;
    bool listening_ = false;
#if defined(_WIN32)
    bool initialized_ = false;
#endif
    std::jthread worker_;
};

} // namespace qvn::testing
