#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>
#include <vector>

#include "application/guide_assembler.hpp"

namespace qvn::application {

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
    explicit GuideStore(std::size_t capacity);

    /// @brief Keeps an event, in place of the one its service announced under the same identifier.
    /// @param event The event.
    /// @param now The present instant, in universal time.
    /// @return True when kept; false when ended, invalid, or the store is full of running events.
    bool put(GuideEvent event, std::chrono::sys_seconds now);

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
    mutable std::mutex mutex_;
    std::map<Key, GuideEvent> events_;
    std::optional<std::chrono::sys_seconds> swept_;
};

} // namespace qvn::application
