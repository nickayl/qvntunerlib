#pragma once

#include <chrono>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>
#include <vector>

#include "application/guide_assembler.hpp"
#include "application/telemetry.hpp"

namespace qvn::application {

/// @brief Names the outcome of an announced guide event.
enum class GuidePutResult {
    /// @brief The event was stored.
    stored,
    /// @brief The event had already ended.
    expired,
    /// @brief The event's time or duration was invalid.
    invalid,
    /// @brief The store could not admit another event.
    capacity_full,
};

/// @brief Reads the events available to a guide.
class GuideEventSource {
public:
    virtual ~GuideEventSource() = default;
    /// @brief Gets the current events.
    /// @return A copy of the events.
    [[nodiscard]] virtual std::vector<GuideEvent> events() const = 0;
protected:
    GuideEventSource() = default;
};

/// @brief Keeps the events the air announced, for any number of threads.
class GuideStore final : public GuideEventSource {
public:
    /// @brief Initializes an empty store.
    /// @param capacity The most events kept at once.
    /// @param telemetry The reporter; it outlives this store.
    GuideStore(std::size_t capacity, Telemetry& telemetry);

    /// @brief Keeps an event, in place of the one its service announced under the same identifier.
    /// @param event The event.
    /// @param now The present instant, in universal time.
    /// @return The stored event or the reason it was refused.
    [[nodiscard]] GuidePutResult put(GuideEvent event, std::chrono::sys_seconds now);

    /// @brief Gets the events kept.
    /// @return A copy of the events, ordered by network, stream, service and identifier.
    [[nodiscard]] std::vector<GuideEvent> events() const override;

    /// @brief Gets the number of events kept.
    /// @return The number of events.
    [[nodiscard]] std::size_t size() const;

private:
    using Key = std::tuple<std::uint16_t, std::uint16_t, std::uint16_t, std::uint16_t>;

    // Sweeps the full store at most once per forward minute.
    void sweep(std::chrono::sys_seconds now);

    std::size_t capacity_;
    Telemetry& telemetry_;
    std::atomic_flag invalid_reported_{};
    std::atomic_flag capacity_reported_{};
    mutable std::mutex mutex_;
    std::map<Key, GuideEvent> events_;
    std::optional<std::chrono::sys_seconds> swept_;
};

} // namespace qvn::application
