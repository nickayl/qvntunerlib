#include "delivery/delivery_frontend.hpp"

#include <utility>

namespace qvn::delivery {

DeliveryFrontend::DeliveryFrontend(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}

DeliveryFrontend::~DeliveryFrontend()
{
    stop();
}

std::expected<std::uint16_t, FrontendError> DeliveryFrontend::start(const std::string& host, std::uint16_t port)
{
    if (started_) {
        logger_->warn("The {} frontend was asked to start while serving.", name());
        return std::unexpected(FrontendError::already_started);
    }

    server_.set_payload_max_length(largest_body);
    server_.set_socket_options([](socket_t socket) {
#if defined(_WIN32)
        // On Windows a reusable address lets a second process bind the same port.
        const int exclusive = 1;
        ::setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
#else
        const int reuse = 1;
        ::setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif
    });
    server_.set_logger([this](const httplib::Request& request, const httplib::Response& response) {
        const std::string_view path = request.path.starts_with("/api/v1/recordings/leases/")
            ? "/api/v1/recordings/leases/<id>" : std::string_view(request.path);
        logger_->debug("{} {} {} -> {}", name(), request.method, path, response.status);
    });
    mount(server_);

    const int bound = port == 0 ? server_.bind_to_any_port(host) : (server_.bind_to_port(host, port) ? port : -1);
    if (bound <= 0) {
        logger_->error("The {} frontend could not bind {}:{}.", name(), host, port);
        return std::unexpected(FrontendError::bind_failed);
    }

    serving_ = std::jthread([this] { server_.listen_after_bind(); });
    server_.wait_until_ready();
    started_ = true;
    logger_->info("The {} frontend serves on {}:{}.", name(), host, bound);
    return static_cast<std::uint16_t>(bound);
}

void DeliveryFrontend::stop()
{
    if (!started_) {
        return;
    }
    server_.stop();
    if (serving_.joinable()) {
        serving_.join();
    }
    started_ = false;
    logger_->info("The {} frontend stopped.", name());
}

} // namespace qvn::delivery
