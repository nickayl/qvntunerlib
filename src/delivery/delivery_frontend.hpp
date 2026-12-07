#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include <httplib.h>
#include <spdlog/logger.h>

namespace qvn::delivery {

namespace testing { class FrontendProbe; }

/// @brief Names why a frontend did not start.
enum class FrontendError {
    /// @brief The address or port could not be bound.
    bind_failed,
    /// @brief The frontend is already serving.
    already_started,
};

/// @brief Gets the stable code of a frontend failure.
/// @param error The failure.
/// @return A lowercase, dot-separated code.
[[nodiscard]] constexpr std::string_view code_of(FrontendError error) noexcept
{
    switch (error) {
    case FrontendError::bind_failed:
        return "frontend.bind_failed";
    case FrontendError::already_started:
        return "frontend.already_started";
    }
    return "frontend.unknown";
}

/// @brief Serves a protocol through a common, non-overridable lifecycle.
class DeliveryFrontend {
public:
    virtual ~DeliveryFrontend() = default;
    DeliveryFrontend(const DeliveryFrontend&) = delete;
    DeliveryFrontend& operator=(const DeliveryFrontend&) = delete;

    /// @brief Binds the address and serves on a thread of its own.
    /// @param host The address to bind, such as "127.0.0.1".
    /// @param port The port, or zero for any free one.
    /// @return The port bound, or why the frontend did not start.
    [[nodiscard]] std::expected<std::uint16_t, FrontendError> start(const std::string& host, std::uint16_t port);

    /// @brief Stops serving and waits for the serving thread; does nothing when not started.
    void stop();

protected:
    /// @brief Makes a frontend that logs through a logger.
    /// @param logger The logger of the host.
    explicit DeliveryFrontend(std::shared_ptr<spdlog::logger> logger);

    /// @brief Gets the name the frontend is logged by.
    /// @return A short constant name.
    [[nodiscard]] virtual std::string_view name() const = 0;

    /// @brief Gets the logger of the host.
    /// @return The logger.
    [[nodiscard]] spdlog::logger& log() const noexcept { return *logger_; }

    /// @brief Binds and starts the protocol transport.
    [[nodiscard]] virtual std::expected<std::uint16_t, FrontendError> bind(const std::string& host, std::uint16_t port) = 0;
    /// @brief Stops the protocol transport.
    virtual void shutdown() = 0;

private:
    std::shared_ptr<spdlog::logger> logger_;
    bool started_ = false;
};

/// @brief Serves bounded HTTP routes on a private HTTP server.
class HttpDeliveryFrontend : public DeliveryFrontend {
public:
    /// @brief The largest request body any HTTP frontend reads.
    static constexpr std::size_t largest_body = 64 * 1024;
    ~HttpDeliveryFrontend() override;

protected:
    using DeliveryFrontend::DeliveryFrontend;

    /// @brief Mounts the routes of the protocol.
    /// @param server The server to mount them on.
    virtual void mount(httplib::Server& server) = 0;

    /// @brief Gets the canonical, non-sensitive route name for logging.
    /// @param request The request being logged.
    /// @return A fixed route name, never its arguments.
    [[nodiscard]] virtual std::string_view log_route(const httplib::Request& request) const = 0;

private:
    friend class testing::FrontendProbe;
    void configure(httplib::Server& server);
    [[nodiscard]] std::expected<std::uint16_t, FrontendError> bind(const std::string& host, std::uint16_t port) override;
    void shutdown() override;
    std::unique_ptr<httplib::Server> server_;
    std::jthread serving_;
};

} // namespace qvn::delivery
