#pragma once

#include <BasicUsageEnvironment.hh>
#include <liveMedia.hh>

#include <concepts>
#include <memory>
#include <stdexcept>

namespace qvn::adapters {

/// @brief Retains the scheduler and usage environment of one LIVE555 thread.
class Live555Environment final {
    struct Reclaim {
        void operator()(UsageEnvironment* value) const noexcept { value->reclaim(); }
    };

public:
    Live555Environment() : scheduler_(BasicTaskScheduler::createNew())
    {
        if (!scheduler_) { throw std::runtime_error("LIVE555 scheduler unavailable"); }
        environment_.reset(BasicUsageEnvironment::createNew(*scheduler_));
        if (!environment_) { throw std::runtime_error("LIVE555 environment unavailable"); }
    }

    /// @brief Gets the event scheduler.
    [[nodiscard]] TaskScheduler& scheduler() const noexcept { return *scheduler_; }
    /// @brief Gets the environment owned by the scheduler.
    [[nodiscard]] UsageEnvironment& environment() const noexcept { return *environment_; }

private:
    std::unique_ptr<TaskScheduler> scheduler_;
    std::unique_ptr<UsageEnvironment, Reclaim> environment_;
};

/// @brief Closes a LIVE555 medium with its own allocator.
template<std::derived_from<Medium> T>
struct MediumCloser {
    void operator()(T* value) const noexcept { Medium::close(value); }
};

/// @brief Owns a LIVE555 medium.
template<std::derived_from<Medium> T>
using MediumOwner = std::unique_ptr<T, MediumCloser<T>>;

} // namespace qvn::adapters
