#include "application/guide_store.hpp"

#include <utility>

namespace qvn::application {

GuideStore::GuideStore(std::size_t capacity) : capacity_(capacity) {}

bool GuideStore::put(GuideEvent event, std::chrono::sys_seconds now)
{
    if (event.lasts <= std::chrono::seconds::zero() || event.starts + event.lasts <= now) {
        return false;
    }

    const Key key(event.original_network, event.transport_stream, event.service.value(), event.event);
    const std::scoped_lock lock(mutex_);
    const auto kept = events_.find(key);
    if (kept != events_.end()) {
        kept->second = std::move(event);
        return true;
    }
    if (events_.size() >= capacity_) {
        sweep(now);
    }
    if (events_.size() >= capacity_) {
        return false;
    }
    events_.emplace(key, std::move(event));
    return true;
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
    if (now < swept_ + std::chrono::minutes(1)) {
        return;
    }
    swept_ = now;
    std::erase_if(events_, [now](const auto& entry) { return entry.second.starts + entry.second.lasts <= now; });
}

} // namespace qvn::application