#include "adapters/usbhost/usbhost_session.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#if defined(_WIN32)
#include <winsock2.h>
#include <afunix.h>
#else
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace qvn::adapters {

namespace {

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using application::TunerError;
using namespace std::chrono_literals;
constexpr std::size_t max_line = 4096;
constexpr std::size_t packet_size = 188;
constexpr auto control_wait = 2s;

#if defined(_WIN32)
using NativeSocket = SOCKET;
constexpr NativeSocket invalid_socket = INVALID_SOCKET;
#else
using NativeSocket = int;
constexpr NativeSocket invalid_socket = -1;
#endif

class LocalSocket final {
public:
    LocalSocket() = default;
    LocalSocket(const LocalSocket&) = delete;
    LocalSocket& operator=(const LocalSocket&) = delete;
    ~LocalSocket()
    {
        if (socket_ != invalid_socket) {
#if defined(_WIN32)
            ::closesocket(socket_);
#else
            ::close(socket_);
#endif
        }
#if defined(_WIN32)
        if (initialized_) {
            WSACleanup();
        }
#endif
    }

    [[nodiscard]] bool connect(const std::string& path)
    {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (path.empty() || path.size() >= sizeof(address.sun_path) || path.find('\0') != std::string::npos) {
            return false;
        }
#if defined(_WIN32)
        WSADATA data{};
        initialized_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        if (!initialized_) {
            return false;
        }
#endif
        std::memcpy(address.sun_path, path.data(), path.size());
        socket_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (socket_ == invalid_socket) {
            return false;
        }
#if defined(SO_NOSIGPIPE) && !defined(_WIN32)
        const int enabled = 1;
        if (::setsockopt(socket_, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0) {
            return false;
        }
#endif
#if defined(_WIN32)
        u_long mode = 1;
        if (::ioctlsocket(socket_, FIONBIO, &mode) != 0) {
            return false;
        }
        const int size = static_cast<int>(sizeof(address));
#else
        if (::fcntl(socket_, F_SETFL, O_NONBLOCK) < 0) {
            return false;
        }
        const auto size = static_cast<socklen_t>(sizeof(address));
#endif
        if (::connect(socket_, reinterpret_cast<const sockaddr*>(&address), size) == 0) {
            return true;
        }
        if (!ready(true, Clock::now() + control_wait)) {
            return false;
        }
        int error = 1;
#if defined(_WIN32)
        int length = sizeof(error);
        return ::getsockopt(socket_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) == 0 && error == 0;
#else
        socklen_t length = sizeof(error);
        return ::getsockopt(socket_, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && error == 0;
#endif
    }

    [[nodiscard]] bool send(const Json& message, Clock::time_point deadline)
    {
        std::string text = message.dump() + "\n";
        std::size_t sent = 0;
        while (sent < text.size() && ready(true, deadline)) {
#if defined(_WIN32)
            const int n = ::send(socket_, text.data() + sent, static_cast<int>(text.size() - sent), 0);
#else
#if defined(MSG_NOSIGNAL)
            constexpr int flags = MSG_NOSIGNAL;
#else
            constexpr int flags = 0;
#endif
            const auto n = ::send(socket_, text.data() + sent, text.size() - sent, flags);
#endif
            if (n <= 0) {
                return false;
            }
            sent += static_cast<std::size_t>(n);
        }
        return sent == text.size();
    }

    [[nodiscard]] std::optional<Json> line(Clock::time_point deadline)
    {
        for (;;) {
            const auto newline = pending_.find('\n');
            if (newline < max_line) {
                auto message = Json::parse(pending_.substr(0, newline), nullptr, false);
                pending_.erase(0, newline + 1);
                if (!message.is_object()) {
                    return std::nullopt;
                }
                return std::optional<Json>(std::in_place, std::move(message));
            }
            if (pending_.size() >= max_line || !fill(deadline)) {
                return std::nullopt;
            }
        }
    }

    [[nodiscard]] std::span<const std::uint8_t> packets()
    {
        pending_.erase(0, returned_);
        returned_ = 0;
        static_cast<void>(fill(Clock::now()));
        returned_ = pending_.size() / packet_size * packet_size;
        return {reinterpret_cast<const std::uint8_t*>(pending_.data()), returned_};
    }

    [[nodiscard]] bool ended() const noexcept { return ended_; }

private:
    [[nodiscard]] bool ready(bool writing, Clock::time_point deadline) const
    {
        if (socket_ == invalid_socket) {
            return false;
        }
#if !defined(_WIN32)
        if (socket_ >= FD_SETSIZE) {
            return false;
        }
#endif
        const auto left = std::max(Clock::duration::zero(), deadline - Clock::now());
        const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(left).count();
        timeval timeout{static_cast<long>(micros / 1'000'000), static_cast<long>(micros % 1'000'000)};
        fd_set sockets;
        FD_ZERO(&sockets);
        FD_SET(socket_, &sockets);
#if defined(_WIN32)
        constexpr int nfds = 0;
#else
        const int nfds = socket_ + 1;
#endif
        return ::select(nfds, writing ? nullptr : &sockets, writing ? &sockets : nullptr, nullptr, &timeout) > 0;
    }

    [[nodiscard]] bool fill(Clock::time_point deadline)
    {
        if (ended_ || !ready(false, deadline)) {
            return false;
        }
        std::array<char, 16 * 1024> chunk{};
#if defined(_WIN32)
        const int n = ::recv(socket_, chunk.data(), static_cast<int>(chunk.size()), 0);
#else
        const auto n = ::recv(socket_, chunk.data(), chunk.size(), 0);
#endif
        if (n <= 0) {
            ended_ = true;
            return false;
        }
        pending_.append(chunk.data(), static_cast<std::size_t>(n));
        return true;
    }

    NativeSocket socket_ = invalid_socket;
#if defined(_WIN32)
    bool initialized_ = false;
#endif
    std::string pending_;
    std::size_t returned_ = 0;
    bool ended_ = false;
};

class BridgeCarrier final : private domain::MultiplexVisitor<std::optional<Json>> {
public:
    [[nodiscard]] std::optional<Json> command(const domain::Multiplex& mux) { return mux.accept(*this); }

private:
    std::optional<Json> visit(const domain::TerrestrialMultiplex& mux) override
    {
        constexpr std::array<std::uint32_t, 6> widths{1'712'000, 5'000'000, 6'000'000, 7'000'000, 8'000'000, 10'000'000};
        if (mux.frequency().hertz() > 1'002'000'000 || !std::ranges::contains(widths, mux.bandwidth_hertz())) {
            return std::nullopt;
        }
        Json request{{"command", "tune"}, {"delivery_system", mux.generation() == domain::TerrestrialGeneration::second ? "DVBT2" : "DVBT"},
            {"frequency_hz", mux.frequency().hertz()}, {"bandwidth_hz", mux.bandwidth_hertz()}};
        if (const auto plp = mux.plp()) {
            request["plp"] = plp->value();
        }
        return std::optional<Json>(std::in_place, std::move(request));
    }
    std::optional<Json> visit(const domain::CableMultiplex&) override { return std::nullopt; }
    std::optional<Json> visit(const domain::SatelliteMultiplex&) override { return std::nullopt; }
    std::optional<Json> visit(const domain::AtscMultiplex&) override { return std::nullopt; }
};

std::expected<void, TunerError> greet(LocalSocket& socket, const std::string& path, std::string_view role)
{
    if (!socket.connect(path)) {
        return std::unexpected(TunerError::gone);
    }
    const auto deadline = Clock::now() + control_wait;
    if (!socket.send(Json{{"protocol", 2}, {"role", role}}, deadline)) {
        return std::unexpected(TunerError::gone);
    }
    const auto message = socket.line(deadline);
    if (!message || !message->contains("protocol") || (*message)["protocol"] != 2) {
        SPDLOG_LOGGER_WARN(spdlog::default_logger(), "USB bridge protocol version two was not accepted.");
        return std::unexpected(TunerError::failed);
    }
    if (message->contains("ok") && (*message)["ok"] == true && message->contains("server") && (*message)["server"] == "qvnusbdvb") {
        return {};
    }
    if (message->contains("error") && ((*message)["error"] == "control.busy" || (*message)["error"] == "stream.busy")) {
        return std::unexpected(TunerError::busy);
    }
    return std::unexpected(TunerError::failed);
}

} // namespace

struct UsbHostSession::Connection {
    LocalSocket control;
    LocalSocket stream;
    std::uint64_t next_id = 0;
    bool stream_closed = false;

    [[nodiscard]] std::expected<Json, TunerError> request(Json message)
    {
        const auto deadline = Clock::now() + control_wait;
        const auto id = ++next_id;
        message["id"] = id;
        if (!control.send(message, deadline)) {
            return std::unexpected(TunerError::gone);
        }
        while (Clock::now() <= deadline) {
            const auto reply = control.line(deadline);
            if (!reply) {
                return std::unexpected(control.ended() ? TunerError::gone : TunerError::failed);
            }
            if (reply->contains("event")) {
                if ((*reply)["event"] == "stream.closed") {
                    stream_closed = true;
                    if (reply->contains("reason")) {
                        const auto& reason = (*reply)["reason"];
                        if (reason == "slow_consumer") {
                            SPDLOG_LOGGER_WARN(spdlog::default_logger(), "USB bridge closed the stream: slow_consumer.");
                        } else if (reason == "unexpected_data") {
                            SPDLOG_LOGGER_WARN(spdlog::default_logger(), "USB bridge closed the stream: unexpected_data.");
                        } else if (reason == "client_left") {
                            SPDLOG_LOGGER_DEBUG(spdlog::default_logger(), "USB bridge closed the stream: client_left.");
                        }
                    }
                }
                continue;
            }
            if (!reply->contains("id") || (*reply)["id"] != id || !reply->contains("ok")) {
                return std::unexpected(TunerError::failed);
            }
            if ((*reply)["ok"] == true) {
                return *reply;
            }
            return std::unexpected(reply->contains("error") && (*reply)["error"] == "device.removed" ? TunerError::gone : TunerError::failed);
        }
        return std::unexpected(TunerError::failed);
    }
};

UsbHostSession::UsbHostSession(std::string source, std::size_t index, std::chrono::milliseconds wait)
    : source_(std::move(source)), index_(index), wait_(wait) {}

UsbHostSession::~UsbHostSession() { stop(); }

std::expected<void, TunerError> UsbHostSession::start(const domain::Multiplex& multiplex)
{
    stop();
    const auto request = BridgeCarrier().command(multiplex);
    if (index_ != 0 || !request) {
        return std::unexpected(TunerError::failed);
    }
    auto opened = std::make_unique<Connection>();
    if (auto control = greet(opened->control, source_, "control"); !control) {
        return control;
    }
    if (auto tuned = opened->request(*request); !tuned) {
        return std::unexpected(tuned.error());
    }
    connection_ = std::move(opened);
    const auto deadline = Clock::now() + wait_;
    do {
        const auto status = signal();
        if (!status) {
            stop();
            return std::unexpected(status.error());
        }
        if (status->locked) {
            if (auto stream = greet(connection_->stream, source_, "stream"); !stream) {
                stop();
                return stream;
            }
            return {};
        }
        std::this_thread::sleep_for(50ms);
    } while (Clock::now() < deadline);
    stop();
    return std::unexpected(TunerError::no_signal);
}

void UsbHostSession::stop() noexcept { connection_.reset(); }

std::span<const std::uint8_t> UsbHostSession::packets()
{
    return connection_ ? connection_->stream.packets() : std::span<const std::uint8_t>{};
}

std::expected<application::SignalReading, TunerError> UsbHostSession::signal()
{
    if (!connection_ || connection_->stream.ended() || connection_->stream_closed) {
        return std::unexpected(TunerError::gone);
    }
    const auto status = connection_->request(Json{{"command", "status"}});
    if (!status) {
        return std::unexpected(status.error());
    }
    if (connection_->stream_closed) {
        return std::unexpected(TunerError::gone);
    }
    if (!status->contains("state")) {
        return std::unexpected(TunerError::failed);
    }
    const auto& state = (*status)["state"];
    if (state == "removed") {
        return std::unexpected(TunerError::gone);
    }
    if (state == "no_signal") {
        return std::unexpected(TunerError::no_signal);
    }
    if (state == "locked" || state == "tuning") {
        return application::SignalReading{state == "locked", {}, {}};
    }
    return std::unexpected(TunerError::failed);
}

std::optional<application::TunerDevice> UsbHostSession::device()
{
    Connection probe;
    if (auto opened = greet(probe.control, source_, "control"); !opened) {
        if (opened.error() == TunerError::busy) {
            return application::TunerDevice{"USB tuner", "", {"DVB-T", "DVB-T2"}};
        }
        return std::nullopt;
    }
    const auto info = probe.request(Json{{"command", "info"}});
    if (!info || !info->contains("name") || !(*info)["name"].is_string() || !info->contains("state") || (*info)["state"] == "removed") {
        return std::nullopt;
    }
    return application::TunerDevice{(*info)["name"].get<std::string>(), "", {"DVB-T", "DVB-T2"}};
}

} // namespace qvn::adapters
