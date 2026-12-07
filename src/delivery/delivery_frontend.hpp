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

/// @brief Serves one protocol over HTTP: the base binds, bounds and logs, a leaf mounts its routes.
class DeliveryFrontend {
public:
    /// @brief The largest request body any frontend reads.
    static constexpr std::size_t largest_body = 64 * 1024;

    virtual ~DeliveryFrontend();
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

    /// @brief Mounts the routes of the protocol.
    /// @param server The server to mount them on.
    virtual void mount(httplib::Server& server) = 0;

    /// @brief Gets the canonical, non-sensitive route name for logging.
    /// @param request The request being logged.
    /// @return A fixed route name, never its arguments.
    [[nodiscard]] virtual std::string_view log_route(const httplib::Request& request) const = 0;

    /// @brief Gets the logger of the host.
    /// @return The logger.
    [[nodiscard]] spdlog::logger& log() const noexcept { return *logger_; }

private:
    /// @brief Allows the in-process fuzz harness to configure real routes.
    friend class testing::FrontendProbe;
    void configure(httplib::Server& server);
    std::shared_ptr<spdlog::logger> logger_;
    std::unique_ptr<httplib::Server> server_;
    std::jthread serving_;

};

} // namespace qvn::delivery
