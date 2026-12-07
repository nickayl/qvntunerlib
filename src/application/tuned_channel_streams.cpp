#include "application/tuned_channel_streams.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace qvn::application {

namespace {

[[nodiscard]] constexpr ChannelOpenError refusal_of(TunerError error) noexcept
{
    switch (error) {
    case TunerError::busy:
        return ChannelOpenError::tuner_busy;
    case TunerError::no_signal:
        return ChannelOpenError::no_signal;
    case TunerError::gone:
    case TunerError::failed:
        return ChannelOpenError::failed;
    }
    return ChannelOpenError::failed;
}

} // namespace

// One tuner locked to one multiplex, for as long as a viewer holds it.
class TunedChannelStreams::Reception final {
public:
    Reception(MultiplexKey tuned_to, std::size_t backlog) : key(tuned_to), packets(backlog) {}

    ~Reception()
    {
        if (stream) {
            stream->stop();
        }
    }

    MultiplexKey key;
    PacketFanOut packets;
    // After the fan-out: the stream publishes into it until destroyed.
    std::unique_ptr<MultiplexStream> stream;
};

class TunedChannelStreams::Stream final : public ChannelStream {
public:
    Stream(TunedChannelStreams& owner, Lease<ViewerClaim> lease, std::shared_ptr<Reception> reception,
        std::shared_ptr<PacketFanOut::Reader> reader, std::unique_ptr<ServiceFilter> filter)
        : owner_(owner), lease_(std::move(lease)), reception_(std::move(reception)), reader_(std::move(reader)), filter_(std::move(filter))
    {
    }

    ~Stream() override
    {
        // The tuner stops before another viewer can be given it.
        const std::scoped_lock lock(owner_.mutex_);
        reader_.reset();
        reception_.reset();
    }

    std::expected<std::vector<std::uint8_t>, StreamEnd> read(std::chrono::milliseconds wait) override
    {
        const auto until = std::chrono::steady_clock::now() + wait;
        std::vector<std::uint8_t> kept;
        for (;;) {
            if (lease_.revoked()) {
                return std::unexpected(StreamEnd::source_ended);
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
            const auto packets = reader_->read(std::max(left, std::chrono::milliseconds::zero()));
            if (!packets) {
                return std::unexpected(packets.error());
            }
            filter_->filter(*packets, kept);
            if (!kept.empty()) {
                return kept;
            }
            if (std::chrono::steady_clock::now() >= until) {
                return std::unexpected(StreamEnd::idle);
            }
        }
    }

private:
    TunedChannelStreams& owner_;
    Lease<ViewerClaim> lease_;
    std::shared_ptr<Reception> reception_;
    std::shared_ptr<PacketFanOut::Reader> reader_;
    std::unique_ptr<ServiceFilter> filter_;
};

TunedChannelStreams::TunedChannelStreams(const Lineup& lineup, MultiplexSharing& sharing, ReceptionFactory& factory,
    std::size_t viewer_backlog)
    : lineup_(lineup), sharing_(sharing), factory_(factory), viewer_backlog_(viewer_backlog)
{
}

TunedChannelStreams::~TunedChannelStreams() = default;

std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> TunedChannelStreams::open(std::uint32_t number)
{
    const auto channel = lineup_.channel(number);
    if (!channel) {
        return std::unexpected(ChannelOpenError::unknown_channel);
    }
    const MultiplexKey key = MultiplexKeyReader().read(*channel->carrier);
    auto lease = sharing_.lease<ViewerClaim>(key);
    if (!lease) {
        return std::unexpected(ChannelOpenError::tuner_busy);
    }

    const std::scoped_lock lock(mutex_);
    if (receptions_.size() <= lease->tuner()) {
        receptions_.resize(lease->tuner() + 1);
    }
    std::shared_ptr<Reception> reception = receptions_[lease->tuner()].lock();
    if (reception && !(reception->key == key)) {
        // Viewers whose lease was revoked still hold the tuner: it is taken from them now.
        reception->stream->stop();
        reception.reset();
    }
    if (!reception) {
        reception = std::make_shared<Reception>(key, viewer_backlog_);
        reception->stream = factory_.stream(lease->tuner(), reception->packets);
        if (const auto started = reception->stream->start(*channel->carrier); !started) {
            return std::unexpected(refusal_of(started.error()));
        }
        receptions_[lease->tuner()] = reception;
    }

    auto reader = reception->packets.subscribe();
    return std::make_unique<Stream>(*this, std::move(*lease), std::move(reception), std::move(reader),
        factory_.filter(channel->numbered.service.service));
}

} // namespace qvn::application