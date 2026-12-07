#include "application/lineup.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace qvn::application {

void Lineup::replace(std::vector<Channel> channels)
{
    replace_with_origin(std::move(channels), LineupOrigin::scanned);
}

void Lineup::replace_restored(std::vector<Channel> channels)
{
    replace_with_origin(std::move(channels), LineupOrigin::restored);
}

void Lineup::replace_with_origin(std::vector<Channel> channels, LineupOrigin origin)
{
    std::vector<Channel> kept;
    std::set<std::uint32_t> numbers;
    for (Channel& channel : channels) {
        if (channel.carrier && numbers.insert(channel.numbered.number).second) {
            kept.push_back(std::move(channel));
        }
    }
    const std::scoped_lock lock(mutex_);
    if (kept.empty() || (origin == LineupOrigin::restored && origin_ != LineupOrigin::empty)) {
        return;
    }
    channels_ = std::move(kept);
    origin_ = channels_.empty() ? LineupOrigin::empty : origin;
}

LineupOrigin Lineup::origin() const
{
    const std::scoped_lock lock(mutex_);
    return origin_;
}

std::vector<NumberedService> Lineup::services() const
{
    const std::scoped_lock lock(mutex_);
    std::vector<NumberedService> services;
    services.reserve(channels_.size());
    for (const Channel& channel : channels_) {
        services.push_back(channel.numbered);
    }
    return services;
}

std::vector<Channel> Lineup::snapshot() const
{
    const std::scoped_lock lock(mutex_);
    return channels_;
}

std::optional<Channel> Lineup::channel(std::uint32_t number) const
{
    const std::scoped_lock lock(mutex_);
    const auto found = std::ranges::find_if(channels_, [number](const Channel& each) { return each.numbered.number == number; });
    return found == channels_.end() ? std::nullopt : std::optional(*found);
}

} // namespace qvn::application
