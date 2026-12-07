#include "application/guide_store.hpp"

#include <utility>

namespace qvn::application {

GuideStore::GuideStore(std::size_t capacity, Telemetry& telemetry) : capacity_(capacity), telemetry_(telemetry) {}

GuidePutResult GuideStore::put(GuideEvent event, std::chrono::sys_seconds now)
{
    constexpr auto longest = std::chrono::hours(99) + std::chrono::minutes(59) + std::chrono::seconds(59);
    if (event.lasts <= std::chrono::seconds::zero() || event.lasts > longest
        || event.starts > std::chrono::sys_seconds::max() - event.lasts) {
        if (!invalid_reported_.test_and_set()) {
            telemetry_.report(TelemetryLevel::warning, "guide.invalid", "Invalid guide event refused.");
        }
        return GuidePutResult::invalid;
    }
    if (event.starts + event.lasts <= now) { return GuidePutResult::expired; }

    const Key key(event.original_network, event.transport_stream, event.service.value(), event.event);
    std::unique_lock lock(mutex_);
    const auto kept = events_.find(key);
    if (kept != events_.end()) {
        kept->second = std::move(event);
        return GuidePutResult::stored;
    }
    if (events_.size() >= capacity_) {
        sweep(now);
    }
    if (events_.size() >= capacity_) {
        lock.unlock();
        if (!capacity_reported_.test_and_set()) {
            telemetry_.report(TelemetryLevel::warning, "guide.capacity", "Guide event capacity reached.");
        }
        return GuidePutResult::capacity_full;
    }
    events_.emplace(key, std::move(event));
    return GuidePutResult::stored;
}

std::vector<GuideEvent> GuideStore::events() const
{
    const std::scoped_lock lock(mutex_);
    std::vector<GuideEvent> copy;
    copy.reserve(events_.size());
    for (const auto& [key, event] : events_) {
        copy.push_back(event);
    }
    return copy;
}

std::size_t GuideStore::size() const
{
    const std::scoped_lock lock(mutex_);
    return events_.size();
}

void GuideStore::sweep(std::chrono::sys_seconds now)
{
    constexpr auto interval = std::chrono::minutes(1);
    if (swept_ && now >= *swept_ &&
        (*swept_ > std::chrono::sys_seconds::max() - interval || now < *swept_ + interval)) {
        return;
    }
    swept_ = now;
    std::erase_if(events_, [now](const auto& entry) { return entry.second.starts + entry.second.lasts <= now; });
}

} // namespace qvn::application
