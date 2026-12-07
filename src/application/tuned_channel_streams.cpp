#include "application/tuned_channel_streams.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <optional>
#include <utility>
#include <variant>


namespace qvn::application {

namespace {

[[nodiscard]] constexpr ChannelOpenError refusal_of(TunerError error) noexcept
{
    switch (error) {
    case TunerError::busy:
        return ChannelOpenError::tuner_busy;
    case TunerError::no_signal:
        return ChannelOpenError::no_signal;
    case TunerError::plp_required:
        return ChannelOpenError::plp_required;
    case TunerError::plp_unsupported:
        return ChannelOpenError::plp_unsupported;
    case TunerError::gone:
    case TunerError::failed:
        return ChannelOpenError::failed;
    }
    return ChannelOpenError::failed;
}

[[nodiscard]] std::string encode_id(const std::array<std::uint8_t, 16>& bytes)
{
    constexpr std::string_view hex = "0123456789abcdef";
    std::string id;
    id.reserve(32);
    for (const auto byte : bytes) {
        id += hex[byte >> 4];
        id += hex[byte & 0x0f];
    }
    return id;
}

} // namespace

/// @brief One physical reception, shared by holders of the same multiplex.
class TunedChannelStreams::Reception final {
public:
    Reception(MultiplexKey tuned_to, std::size_t backlog) : key(tuned_to), packets(backlog) {}
    ~Reception() { stop(); }

    void stop()
    {
        if (stream) {
            stream->stop();
            stream.reset();
        }
        packets.close();
    }

    MultiplexKey key;
    PacketFanOut packets;
    std::unique_ptr<MultiplexStream> stream;
};

/// @brief A claim preserves the channel's carrier even when the line-up changes.
struct TunedChannelStreams::Recording {
    Recording(RecordingLease descriptor, Channel recorded, Lease<RecordingClaim> held, Clock::time_point expiry)
        : info(std::move(descriptor)), channel(std::move(recorded)), lease(std::move(held)), deadline(expiry) {}

    RecordingLease info;
    Channel channel;
    std::optional<Lease<RecordingClaim>> lease;
    Clock::time_point deadline;
    bool streamed = false;
    std::atomic<bool> released = false;
};

class TunedChannelStreams::Stream final : public ChannelStream {
public:
    using Claim = std::variant<Lease<ViewerClaim>, std::shared_ptr<Recording>>;

    Stream(TunedChannelStreams& owner, Claim claim, std::shared_ptr<Reception> reception, std::unique_ptr<ServiceFilter> filter)
        : owner_(owner), claim_(std::move(claim)), reception_(std::move(reception)), reader_(reception_->packets.subscribe()),
          filter_(std::move(filter)) {}

    ~Stream() override
    {
        const std::scoped_lock lock(owner_.mutex_);
        reader_.reset();
        reception_.reset();
    }

    std::expected<std::vector<std::uint8_t>, StreamEnd> read(std::chrono::milliseconds wait) override
    {
        const auto until = Clock::now() + wait;
        std::vector<std::uint8_t> kept;
        for (;;) {
            if (revoked()) {
                return std::unexpected(StreamEnd::source_ended);
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now());
            auto packets = reader_->read(std::max(left, std::chrono::milliseconds::zero()));
            if (revoked()) {
                return std::unexpected(StreamEnd::source_ended);
            }
            if (!packets) {
                return std::unexpected(packets.error());
            }
            if (!filter_) {
                return std::move(*packets);
            }
            filter_->filter(*packets, kept);
            if (!kept.empty()) {
                return kept;
            }
            if (Clock::now() >= until) {
                return std::unexpected(StreamEnd::idle);
            }
        }
    }

private:
    [[nodiscard]] bool revoked() const
    {
        if (const auto* viewer = std::get_if<Lease<ViewerClaim>>(&claim_)) {
            return viewer->revoked();
        }
        return std::get<std::shared_ptr<Recording>>(claim_)->released.load();
    }

    TunedChannelStreams& owner_;
    Claim claim_;
    std::shared_ptr<Reception> reception_;
    std::shared_ptr<PacketFanOut::Reader> reader_;
    std::unique_ptr<ServiceFilter> filter_;
};

TunedChannelStreams::TunedChannelStreams(const Lineup& lineup, MultiplexSharing& sharing, ReceptionFactory& factory,
    RecordingLeaseIds& ids, std::size_t viewer_backlog, Now now)
    : lineup_(lineup), sharing_(sharing), factory_(factory), ids_(ids), viewer_backlog_(viewer_backlog), now_(std::move(now)),
      reaper_([this](std::stop_token stop) { reap(stop); })
{
}

TunedChannelStreams::~TunedChannelStreams()
{
    reaper_.request_stop();
    reaper_.join();
}

std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> TunedChannelStreams::open(std::uint32_t number)
{
    const auto channel = lineup_.channel(number);
    if (!channel) {
        return std::unexpected(ChannelOpenError::unknown_channel);
    }

    const std::scoped_lock lock(mutex_);
    expire();
    auto lease = sharing_.lease<ViewerClaim>(MultiplexKeyReader().read(*channel->carrier));
    if (!lease) {
        return std::unexpected(ChannelOpenError::tuner_busy);
    }

    auto reception = receive(*channel->carrier, lease->tuner());
    if (!reception) {
        return std::unexpected(reception.error());
    }
    auto filter = factory_.filter(channel->numbered.service.service);
    if (!filter) {
        return std::unexpected(ChannelOpenError::failed);
    }
    return std::make_unique<Stream>(*this, std::move(*lease), std::move(*reception), std::move(filter));
}

std::expected<MultiplexView, ChannelOpenError> TunedChannelStreams::open_multiplex(const domain::Multiplex& multiplex)
{
    const std::scoped_lock lock(mutex_);
    expire();
    auto lease = sharing_.lease<ViewerClaim>(MultiplexKeyReader().read(multiplex));
    if (!lease) {
        return std::unexpected(ChannelOpenError::tuner_busy);
    }
    const auto tuner = lease->tuner();
    auto reception = receive(multiplex, tuner);
    if (!reception) {
        return std::unexpected(reception.error());
    }
    return MultiplexView{std::make_unique<Stream>(*this, std::move(*lease), std::move(*reception), nullptr), tuner};
}

std::expected<RecordingLease, ChannelOpenError> TunedChannelStreams::take(std::uint32_t number)
{
    const auto channel = lineup_.channel(number);
    if (!channel) {
        return std::unexpected(ChannelOpenError::unknown_channel);
    }
    const std::scoped_lock lock(mutex_);
    expire();
    const auto bits = ids_.next();
    if (!bits) {
        return std::unexpected(ChannelOpenError::failed);
    }
    auto id = encode_id(*bits);
    if (find_recording(id) != recordings_.end()) {
        return std::unexpected(ChannelOpenError::failed);
    }

    const auto key = MultiplexKeyReader().read(*channel->carrier);
    auto lease = sharing_.lease<RecordingClaim>(key);
    if (!lease) {
        return std::unexpected(ChannelOpenError::tuner_busy);
    }
    stop_previous(lease->tuner(), key);
    RecordingLease info{std::move(id), number, lease->tuner()};
    auto recording = std::make_shared<Recording>(info, *channel, std::move(*lease), now_() + std::chrono::seconds(60));
    recordings_.emplace(info.id, std::move(recording));
    wake();
    return info;
}

std::expected<void, ChannelOpenError> TunedChannelStreams::release(std::string_view id)
{
    const std::scoped_lock lock(mutex_);
    expire();
    const auto found = find_recording(id);
    if (found == recordings_.end()) {
        return std::unexpected(ChannelOpenError::lease_unknown);
    }
    release_recording(found);
    wake();
    return {};
}

std::vector<RecordingLease> TunedChannelStreams::list()
{
    const std::scoped_lock lock(mutex_);
    expire();
    std::vector<RecordingLease> result;
    result.reserve(recordings_.size());
    for (const auto& [id, recording] : recordings_) {
        result.push_back(recording->info);
    }
    return result;
}

std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> TunedChannelStreams::open(std::uint32_t number, std::string_view id)
{
    const std::scoped_lock lock(mutex_);
    expire();
    const auto found = find_recording(id);
    if (found == recordings_.end()) {
        return std::unexpected(ChannelOpenError::lease_unknown);
    }
    const auto& recording = found->second;
    if (recording->info.channel != number) {
        return std::unexpected(ChannelOpenError::lease_channel_mismatch);
    }
    auto reception = receive(*recording->channel.carrier, recording->info.tuner);
    if (!reception) {
        return std::unexpected(reception.error());
    }
    auto filter = factory_.filter(recording->channel.numbered.service.service);
    if (!filter) {
        return std::unexpected(ChannelOpenError::failed);
    }
    auto stream = std::make_unique<Stream>(*this, recording, std::move(*reception), std::move(filter));
    recording->streamed = true;
    wake();
    return stream;
}

std::expected<std::shared_ptr<TunedChannelStreams::Reception>, ChannelOpenError> TunedChannelStreams::receive(const domain::Multiplex& multiplex,
    std::size_t tuner)
{
    const auto key = MultiplexKeyReader().read(multiplex);
    stop_previous(tuner, key);
    if (receptions_.size() <= tuner) {
        receptions_.resize(tuner + 1);
    }
    if (auto existing = receptions_[tuner].lock()) {
        return existing;
    }
    auto reception = std::make_shared<Reception>(key, viewer_backlog_);
    reception->stream = factory_.stream(tuner, reception->packets);
    if (const auto started = reception->stream->start(multiplex); !started) {
        return std::unexpected(refusal_of(started.error()));
    }
    receptions_[tuner] = reception;
    return reception;
}

void TunedChannelStreams::stop_previous(std::size_t tuner, const MultiplexKey& key)
{
    if (tuner < receptions_.size()) {
        if (auto previous = receptions_[tuner].lock(); previous && previous->key != key) {
            previous->stop();
            receptions_[tuner].reset();
        }
    }
}

TunedChannelStreams::Recordings::iterator TunedChannelStreams::find_recording(std::string_view id)
{
    if (id.size() != 32) {
        return recordings_.end();
    }
    auto found = recordings_.end();
    for (auto at = recordings_.begin(); at != recordings_.end(); ++at) {
        unsigned difference = 0;
        for (std::size_t digit = 0; digit < 32; ++digit) {
            difference |= static_cast<unsigned>(at->first[digit] ^ id[digit]);
        }
        if (difference == 0) {
            found = at;
        }
    }
    return found;
}

void TunedChannelStreams::release_recording(Recordings::iterator found)
{
    auto recording = found->second;
    recording->released.store(true);

    const auto tuner = recording->info.tuner;
    if (sharing_.last(*recording->lease) && tuner < receptions_.size()) {
        if (auto reception = receptions_[tuner].lock()) {
            reception->stop();
        }
        receptions_[tuner].reset();
    }
    recording->lease.reset();
    recordings_.erase(found);
}

void TunedChannelStreams::expire()
{
    const auto now = now_();
    for (auto at = recordings_.begin(); at != recordings_.end();) {
        const auto current = at++;
        if (!current->second->streamed && current->second->deadline <= now) {
            release_recording(current);
        }
    }
}

void TunedChannelStreams::wake()
{
    ++generation_;
    changed_.notify_all();
}

void TunedChannelStreams::reap(std::stop_token stop)
{
    std::unique_lock lock(mutex_);
    while (!stop.stop_requested()) {
        expire();
        auto latest = Clock::time_point::max();
        for (const auto& [id, recording] : recordings_) {
            if (!recording->streamed) {
                latest = std::min(latest, recording->deadline);
            }
        }
        const auto generation = generation_;
        const auto changed = [&] { return generation_ != generation; };
        if (latest == Clock::time_point::max()) {
            changed_.wait(lock, stop, changed);
        } else {
            changed_.wait_for(lock, stop, std::max(Clock::duration::zero(), latest - now_()), changed);
        }
    }
}

} // namespace qvn::application
