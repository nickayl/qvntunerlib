#pragma once

#include <chrono>
#include <functional>
#include <thread>

namespace qvn::host {

/// @brief Bounds graceful teardown after a runner requests a stop.
class StopDeadline final {
public:
    /// @brief Starts a watchdog that expires only if teardown remains in progress.
    /// @param stopping Reports the runner's stop request; captured state outlives the watchdog.
    /// @param expired Handles a teardown that exceeded its grace period.
    /// @param grace Time allowed for graceful teardown.
    StopDeadline(std::function<bool()> stopping, std::function<void()> expired,
        std::chrono::milliseconds grace = std::chrono::milliseconds(4500));

private:
    std::jthread watchdog_;
};

} // namespace qvn::host
