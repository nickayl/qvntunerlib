#pragma once

#include <atomic>
#include <concepts>
#include <cstdint>
#include <limits>

namespace qvn::host {

/// @brief Counts logger failures without throwing or wrapping.
/// @tparam Count The unsigned counter representation.
template<std::unsigned_integral Count = std::uint64_t>
    requires (!std::same_as<Count, bool>)
class LogFailureCounter final {
public:
    /// @brief Records one failure, saturating at the maximum value.
    void record() noexcept
    {
        auto previous = count_.load(std::memory_order_relaxed);
        while (previous != (std::numeric_limits<Count>::max)() &&
            !count_.compare_exchange_weak(previous, static_cast<Count>(previous + 1), std::memory_order_relaxed)) {
        }
    }

    /// @brief Gets the cumulative number of logger failures.
    /// @return The saturated count.
    [[nodiscard]] Count value() const noexcept { return count_.load(std::memory_order_relaxed); }

private:
    std::atomic<Count> count_{0};
};

} // namespace qvn::host
