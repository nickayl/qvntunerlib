#include "application/packet_fan_out.hpp"

#include <algorithm>
#include <utility>

namespace qvn::application {

std::expected<std::vector<std::uint8_t>, StreamEnd> PacketFanOut::Reader::read(std::chrono::milliseconds wait)
{
    std::unique_lock lock(mutex_);
    arrived_.wait_for(lock, wait, [this] { return !pending_.empty() || cut_off_ || ended_; });
    if (cut_off_) {
        return std::unexpected(StreamEnd::too_slow);
    }
    if (!pending_.empty()) {
        return std::exchange(pending_, {});
    }
    return std::unexpected(ended_ ? StreamEnd::source_ended : StreamEnd::idle);
}

PacketFanOut::PacketFanOut(std::size_t reader_capacity) : reader_capacity_(reader_capacity) {}

std::shared_ptr<PacketFanOut::Reader> PacketFanOut::subscribe()
{
    auto reader = std::make_shared<Reader>();
    const std::scoped_lock lock(mutex_);
    reader->ended_ = closed_;
    readers_.push_back(reader);
    return reader;
}

void PacketFanOut::publish(std::span<const std::uint8_t> bytes)
{
    const std::scoped_lock lock(mutex_);
    if (closed_) {
        return;
    }
    std::erase_if(readers_, [&](const std::weak_ptr<Reader>& held) {
        const auto reader = held.lock();
        if (!reader) {
            return true;
        }
        const std::scoped_lock reader_lock(reader->mutex_);
        if (reader->cut_off_) {
            return true;
        }
        if (reader->pending_.size() + bytes.size() > reader_capacity_) {
            reader->cut_off_ = true;
            reader->pending_.clear();
        } else {
            reader->pending_.insert(reader->pending_.end(), bytes.begin(), bytes.end());
        }
        reader->arrived_.notify_all();
        return reader->cut_off_;
    });
}

void PacketFanOut::close()
{
    const std::scoped_lock lock(mutex_);
    closed_ = true;
    for (const std::weak_ptr<Reader>& held : readers_) {
        if (const auto reader = held.lock()) {
            const std::scoped_lock reader_lock(reader->mutex_);
            reader->ended_ = true;
            reader->arrived_.notify_all();
        }
    }
}

std::size_t PacketFanOut::readers()
{
    const std::scoped_lock lock(mutex_);
    return static_cast<std::size_t>(std::ranges::count_if(readers_, [](const std::weak_ptr<Reader>& held) {
        const auto reader = held.lock();
        if (!reader) {
            return false;
        }
        const std::scoped_lock reader_lock(reader->mutex_);
        return !reader->cut_off_;
    }));
}

} // namespace qvn::application