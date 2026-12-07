#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>

#include "delivery/delivery_frontend.hpp"

namespace qvn::delivery::testing {

/// @brief Runs the actual configured route handlers without opening any network socket.
class FrontendProbe final {
public:
    explicit FrontendProbe(HttpDeliveryFrontend& frontend) { frontend.configure(server_); }

    void exercise(std::span<const std::uint8_t> request)
    {
        MemoryStream stream(request);
        server_.exercise(stream);
    }

private:
    class MemoryStream final : public httplib::Stream {
    public:
        explicit MemoryStream(std::span<const std::uint8_t> input) : input_(input) {}

        bool is_readable() const override { return !input_.empty(); }
        bool wait_readable() const override { return is_readable(); }
        bool wait_writable() const override { return written_ < output_limit; }
        ssize_t read(char* destination, std::size_t count) override
        {
            const auto taken = std::min(input_.size(), count);
            if (taken != 0) {
                std::memcpy(destination, input_.data(), taken);
                input_ = input_.subspan(taken);
            }
            return static_cast<ssize_t>(taken);
        }
        ssize_t write(const char*, std::size_t count) override
        {
            if (count > output_limit - written_) {
                written_ = output_limit;
                return -1;
            }
            written_ += count;
            return static_cast<ssize_t>(count);
        }
        void get_remote_ip_and_port(std::string& ip, int& port) const override { ip = "127.0.0.1"; port = 1; }
        void get_local_ip_and_port(std::string& ip, int& port) const override { ip = "127.0.0.1"; port = 2; }
        socket_t socket() const override { return INVALID_SOCKET; }
        time_t duration() const override { return 0; }

    private:
        static constexpr std::size_t output_limit = 32 * 1024;
        std::span<const std::uint8_t> input_;
        std::size_t written_ = 0;
    };

    class ProbeServer final : public httplib::Server {
    public:
        void exercise(httplib::Stream& stream)
        {
            bool closed = false;
            static_cast<void>(process_request(stream, "127.0.0.1", 1, "127.0.0.1", 2, true, closed,
                [](httplib::Request&) {}, nullptr));
        }
    };

    ProbeServer server_;
};

} // namespace qvn::delivery::testing
