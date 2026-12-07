#include "host/stop_deadline.hpp"

#include <utility>

namespace qvn::host {

StopDeadline::StopDeadline(std::function<bool()> stopping, std::function<void()> expired, std::chrono::milliseconds grace)
    : watchdog_([stopping = std::move(stopping), expired = std::move(expired), grace](std::stop_token cancelled) {
        while (!cancelled.stop_requested() && !stopping()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        const auto until = std::chrono::steady_clock::now() + grace;
        while (!cancelled.stop_requested()) {
            if (std::chrono::steady_clock::now() >= until) {
                if (!cancelled.stop_requested()) {
                    expired();
                }
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }) {}

} // namespace qvn::host
