#pragma once

#include <cstdint>

namespace qvn::application {

/// @brief Describes a device that has begun to serve.
struct ReadyNotice {
    /// @brief The version of the native interface.
    int api_version;
    /// @brief The port the HDHomeRun documents and channels are served on.
    std::uint16_t device_port;
    /// @brief The port the native interface is served on.
    std::uint16_t api_port;
};

/// @brief Ties the device to whatever runs it: a console, a service manager or a parent process.
class HostLifecycle {
public:
    virtual ~HostLifecycle() = default;
    HostLifecycle(const HostLifecycle&) = delete;
    HostLifecycle& operator=(const HostLifecycle&) = delete;

    /// @brief Tells the runner the device serves.
    /// @param notice What it serves on.
    virtual void ready(const ReadyNotice& notice) = 0;

    /// @brief Determines whether the runner asked the device to stop.
    /// @return `true` once a stop was asked; otherwise, `false`.
    [[nodiscard]] virtual bool stop_requested() const = 0;

protected:
    HostLifecycle() = default;
};

} // namespace qvn::application