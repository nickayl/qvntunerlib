#include "application/multiplex_sharing.hpp"

#include <algorithm>

namespace qvn::application {

MultiplexSharing::MultiplexSharing(std::size_t tuners) : slots_(tuners) {}

std::optional<MultiplexKey> MultiplexSharing::locked_to(std::size_t tuner) const
{
    const std::scoped_lock lock(mutex_);
    return tuner < slots_.size() ? slots_[tuner].multiplex : std::nullopt;
}

std::expected<std::shared_ptr<TunerShare>, LeaseError> MultiplexSharing::take(const MultiplexKey& multiplex, bool recording)
{
    const std::scoped_lock lock(mutex_);
    auto slot = std::ranges::find_if(slots_, [&](const Slot& candidate) { return candidate.multiplex == multiplex; });
    if (slot == slots_.end()) {
        slot = std::ranges::find_if(slots_, [](const Slot& candidate) { return !candidate.multiplex.has_value() && !candidate.reserved; });
    }
    if (slot == slots_.end() && recording) {
        // A recording takes a tuner only viewers hold.
        slot = std::ranges::find_if(slots_, [](const Slot& candidate) {
            return std::ranges::none_of(candidate.holders, [](const Holder& holder) { return holder.recording; });
        });
        if (slot != slots_.end()) {
            for (const Holder& holder : slot->holders) {
                holder.share->revoked.store(true);
            }
            slot->holders.clear();
        }
    }
    if (slot == slots_.end()) {
        return std::unexpected(LeaseError::tuner_busy);
    }

    slot->multiplex = multiplex;
    slot->reserved = false;
    auto share = std::make_shared<TunerShare>(static_cast<std::size_t>(slot - slots_.begin()));
    slot->holders.push_back(Holder{share, recording});
    return share;
}

std::expected<std::shared_ptr<TunerShare>, LeaseError> MultiplexSharing::take_whole()
{
    const std::scoped_lock lock(mutex_);
    const auto slot = std::ranges::find_if(slots_, [](const Slot& candidate) { return !candidate.multiplex && !candidate.reserved; });
    if (slot == slots_.end()) {
        return std::unexpected(LeaseError::tuner_busy);
    }

    slot->reserved = true;
    auto share = std::make_shared<TunerShare>(static_cast<std::size_t>(slot - slots_.begin()));
    slot->holders.push_back(Holder{share, false});
    return share;
}

void MultiplexSharing::release(const TunerShare& share) noexcept
{
    const std::scoped_lock lock(mutex_);
    Slot& slot = slots_[share.tuner];
    const auto removed = std::ranges::remove_if(slot.holders, [&share](const Holder& holder) { return holder.share.get() == &share; });
    // A revoked share is no longer listed: its tuner serves another.
    if (removed.empty()) {
        return;
    }
    slot.holders.erase(removed.begin(), removed.end());
    if (slot.holders.empty()) {
        slot.multiplex.reset();
        slot.reserved = false;
    }
}

} // namespace qvn::application