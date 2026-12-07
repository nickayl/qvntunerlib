#pragma once

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <httplib.h>
#include "delivery/udp_socket.hpp"

namespace qvn::testing {

/// @brief A loopback SAT>IP peer speaking the RTSP sequence and compound RTCP announcements.
class FakeSatIp final {
public:
    FakeSatIp()
    {
        // The UDP sockets initialize the same platform socket runtime.
        for (unsigned attempt = 0; attempt < 16 && !rtp_port_; ++attempt) {
            rtp_ = std::make_unique<delivery::UdpSocket>();
            rtcp_ = std::make_unique<delivery::UdpSocket>();
            const auto first = rtp_->bind("127.0.0.1", 0);
            if (first && *first % 2 == 0 && *first < 65535 && rtcp_->bind("127.0.0.1", static_cast<std::uint16_t>(*first + 1))) {
                rtp_port_ = *first;
            }
        }
        if (!rtp_port_) {
            return;
        }
        listener_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        const auto address = delivery::UdpSocket::address("127.0.0.1", 0);
        if (listener_ == INVALID_SOCKET || !address ||
            ::bind(listener_, reinterpret_cast<const sockaddr*>(&*address), sizeof(*address)) != 0 || ::listen(listener_, 4) != 0) {
            return;
        }
        sockaddr_in bound{};
        socklen_t length = sizeof(bound);
        if (::getsockname(listener_, reinterpret_cast<sockaddr*>(&bound), &length) != 0) {
            return;
        }
        port_ = ntohs(bound.sin_port);
        control_ = std::jthread([this](std::stop_token stop) { run_control(stop); });
        video_ = std::jthread([this](std::stop_token stop) { run_video(stop); });
    }

    ~FakeSatIp()
    {
        control_.request_stop();
        video_.request_stop();
        if (control_.joinable()) { control_.join(); }
        if (video_.joinable()) { video_.join(); }
        if (listener_ != INVALID_SOCKET) { httplib::detail::close_socket(listener_); }
    }

    FakeSatIp(const FakeSatIp&) = delete;
    FakeSatIp& operator=(const FakeSatIp&) = delete;

    [[nodiscard]] bool ready() const noexcept { return port_ != 0; }
    [[nodiscard]] std::string origin() const { return "rtsp://127.0.0.1:" + std::to_string(port_); }
    void busy(bool value) { busy_ = value; }
    void locked(bool value) { locked_ = value; }
    [[nodiscard]] std::vector<std::string> requests()
    {
        const std::scoped_lock guard(mutex_);
        return requests_;
    }

    /// @brief Constructs the APP data carried after the SES1 name.
    [[nodiscard]] std::vector<std::uint8_t> app_data(std::string_view text) const
    {
        std::vector<std::uint8_t> data{0, 0, static_cast<std::uint8_t>(text.size() >> 8), static_cast<std::uint8_t>(text.size())};
        data.insert(data.end(), text.begin(), text.end());
        while (data.size() % 4 != 0) { data.push_back(0); }
        return data;
    }

private:
    [[nodiscard]] std::optional<std::string> read_request(socket_t socket, std::stop_token stop)
    {
        std::string message;
        std::array<char, 2048> chunk{};
        while (!stop.stop_requested() && message.size() < 8192) {
            if (httplib::detail::select_read(socket, 0, 20'000) <= 0) { continue; }
            const auto count = ::recv(socket, chunk.data(), static_cast<int>(chunk.size()), 0);
            if (count <= 0) { return std::nullopt; }
            message.append(chunk.data(), static_cast<std::size_t>(count));
            if (message.find("\r\n\r\n") != std::string::npos) { return message; }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool send(socket_t socket, std::string_view data)
    {
        while (!data.empty()) {
            const auto count = httplib::detail::send_socket(socket, data.data(), data.size(), CPPHTTPLIB_SEND_FLAGS);
            if (count <= 0) { return false; }
            data.remove_prefix(static_cast<std::size_t>(count));
        }
        return true;
    }

    [[nodiscard]] std::string reply(std::string_view request)
    {
        const auto line_end = request.find("\r\n");
        const std::string line(request.substr(0, line_end));
        {
            const std::scoped_lock guard(mutex_);
            requests_.push_back(line);
        }
        const auto cseq_at = request.find("CSeq: ");
        if (cseq_at == std::string_view::npos) { return {}; }
        const auto cseq_end = request.find("\r\n", cseq_at);
        const std::string cseq(request.substr(cseq_at, cseq_end - cseq_at));
        std::string response = "RTSP/1.0 200 OK\r\n" + cseq + "\r\n";
        if (line.starts_with("OPTIONS ")) {
            response += "Public: OPTIONS, SETUP, PLAY, TEARDOWN\r\n";
        } else if (line.starts_with("SETUP ")) {
            if (busy_) {
                return "RTSP/1.0 503 Service Unavailable\r\n" + cseq + "\r\nContent-Length: 0\r\n\r\n";
            }
            const auto ports = request.find("client_port=");
            if (ports == std::string_view::npos) { return {}; }
            const auto begin = ports + 12;
            unsigned port_number = 0;
            const auto parsed = std::from_chars(request.data() + begin, request.data() + request.size(), port_number);
            if (parsed.ec != std::errc{} || port_number == 0 || port_number >= 65535) { return {}; }
            client_port_ = static_cast<std::uint16_t>(port_number);
            response += "Session: 123456;timeout=30\r\ncom.ses.streamID: 7\r\nTransport: RTP/AVP;unicast;source=127.0.0.1;client_port=" +
                std::to_string(port_number) + "-" + std::to_string(port_number + 1) + ";server_port=" +
                std::to_string(*rtp_port_) + "-" + std::to_string(*rtp_port_ + 1) + "\r\n";
        } else if (line.starts_with("PLAY ")) {
            playing_ = true;
            response += "Session: 123456\r\n";
        } else if (line.starts_with("TEARDOWN ")) {
            playing_ = false;
            response += "Session: 123456\r\n";
        }
        return response + "Content-Length: 0\r\n\r\n";
    }

    void run_control(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            if (httplib::detail::select_read(listener_, 0, 20'000) <= 0) { continue; }
            const auto peer = ::accept(listener_, nullptr, nullptr);
            if (peer == INVALID_SOCKET) { continue; }
            while (!stop.stop_requested()) {
                const auto request = read_request(peer, stop);
                if (!request) { break; }
                const auto response = reply(*request);
                if (response.empty() || !send(peer, response)) { break; }
            }
            playing_ = false;
            httplib::detail::close_socket(peer);
        }
    }

    [[nodiscard]] std::vector<std::uint8_t> compound_rtcp() const
    {
        std::vector<std::uint8_t> rtcp{0x80, 200, 0, 6, 0x11, 0x22, 0x33, 0x44};
        rtcp.resize(28, 0);
        const std::array<std::uint8_t, 12> sdes{0x81, 202, 0, 2, 0x11, 0x22, 0x33, 0x44, 1, 1, 'x', 0};
        rtcp.insert(rtcp.end(), sdes.begin(), sdes.end());
        const auto data = app_data(locked_ ? "ver=1.1;tuner=1,200,1,12,546,8,dvbt2,,,,,,;pids=all" :
            "ver=1.1;tuner=1,0,0,0,546,8,dvbt2,,,,,,;pids=all");
        const auto words = static_cast<std::uint16_t>((12 + data.size()) / 4 - 1);
        const std::array<std::uint8_t, 12> app{0x80, 204, static_cast<std::uint8_t>(words >> 8),
            static_cast<std::uint8_t>(words), 0x11, 0x22, 0x33, 0x44, 'S', 'E', 'S', '1'};
        rtcp.insert(rtcp.end(), app.begin(), app.end());
        rtcp.insert(rtcp.end(), data.begin(), data.end());
        return rtcp;
    }

    void run_video(std::stop_token stop)
    {
        std::vector<std::uint8_t> rtp(12 + 188 * 7, 0xff);
        rtp[0] = 0x80; rtp[1] = 33;
        rtp[8] = 0x11; rtp[9] = 0x22; rtp[10] = 0x33; rtp[11] = 0x44;
        for (std::size_t at = 12; at < rtp.size(); at += 188) {
            rtp[at] = 0x47; rtp[at + 1] = 0x1f; rtp[at + 2] = 0xff; rtp[at + 3] = 0x10;
        }
        std::uint16_t sequence = 0;
        while (!stop.stop_requested()) {
            const auto port = client_port_.load();
            if (playing_ && port != 0) {
                ++sequence;
                rtp[2] = static_cast<std::uint8_t>(sequence >> 8); rtp[3] = static_cast<std::uint8_t>(sequence);
                const auto timestamp = std::uint32_t(sequence) * 1800;
                rtp[4] = static_cast<std::uint8_t>(timestamp >> 24); rtp[5] = static_cast<std::uint8_t>(timestamp >> 16);
                rtp[6] = static_cast<std::uint8_t>(timestamp >> 8); rtp[7] = static_cast<std::uint8_t>(timestamp);
                const auto video = delivery::UdpSocket::address("127.0.0.1", port);
                const auto status = delivery::UdpSocket::address("127.0.0.1", static_cast<std::uint16_t>(port + 1));
                if (video && status) {
                    rtp_->send(rtp, *video);
                    const auto compound = compound_rtcp();
                    rtcp_->send(compound, *status);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    std::unique_ptr<delivery::UdpSocket> rtp_;
    std::unique_ptr<delivery::UdpSocket> rtcp_;
    std::optional<std::uint16_t> rtp_port_;
    socket_t listener_ = INVALID_SOCKET;
    std::uint16_t port_ = 0;
    std::atomic<std::uint16_t> client_port_{0};
    std::atomic<bool> busy_{false};
    std::atomic<bool> locked_{true};
    std::atomic<bool> playing_{false};
    std::mutex mutex_;
    std::vector<std::string> requests_;
    std::jthread control_;
    std::jthread video_;
};

} // namespace qvn::testing
