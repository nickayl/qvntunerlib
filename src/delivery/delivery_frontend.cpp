#include "delivery/delivery_frontend.hpp"

#include <chrono>
#include <utility>

#include <spdlog/spdlog.h>

namespace qvn::delivery {

DeliveryFrontend::DeliveryFrontend(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}

DeliveryFrontend::~DeliveryFrontend() { stop(); }

void DeliveryFrontend::configure(httplib::Server& server)
{
    server.set_payload_max_length(largest_body);
    server.set_read_timeout(std::chrono::seconds(2));
    server.set_write_timeout(std::chrono::seconds(10));
    server.set_keep_alive_timeout(std::chrono::seconds(2));
    server.set_keep_alive_max_count(16);
    server.new_task_queue = [] { return new httplib::ThreadPool(8, 32, 64); };
    server.set_socket_options([](socket_t socket) {
#if defined(_WIN32)
        const int exclusive = 1;
        ::setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
#else
        const int reuse = 1;
        ::setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif
    });
    server.set_logger([this](const httplib::Request& request, const httplib::Response& response) {
        SPDLOG_LOGGER_DEBUG(logger_, "{} {} {} -> {}", name(), request.method, log_route(request), response.status);
    });
    mount(server);
}

std::expected<std::uint16_t, FrontendError> DeliveryFrontend::start(const std::string& host, std::uint16_t port)
{
    if (server_) {
        SPDLOG_LOGGER_WARN(logger_, "The {} frontend was asked to start while serving.", name());
        return std::unexpected(FrontendError::already_started);
    }

    auto server = std::make_unique<httplib::Server>();
    configure(*server);
    const int bound = port == 0 ? server->bind_to_any_port(host) : (server->bind_to_port(host, port) ? port : -1);
    if (bound <= 0) {
        SPDLOG_LOGGER_ERROR(logger_, "The {} frontend could not bind its requested port {}.", name(), port);
        return std::unexpected(FrontendError::bind_failed);
    }

    server_ = std::move(server);
    serving_ = std::jthread([this] { server_->listen_after_bind(); });
    server_->wait_until_ready();
    if (!server_->is_running()) {
        stop();
        return std::unexpected(FrontendError::bind_failed);
    }
    SPDLOG_LOGGER_INFO(logger_, "The {} frontend serves on port {}.", name(), bound);
    return static_cast<std::uint16_t>(bound);
}

void DeliveryFrontend::stop()
{
    if (!server_) {
        return;
    }
    server_->stop();
    if (serving_.joinable()) {
        serving_.join();
    }
    server_.reset();
    SPDLOG_LOGGER_INFO(logger_, "The {} frontend stopped.", name());
}

} // namespace qvn::delivery
