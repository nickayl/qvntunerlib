#include "adapters/tsduck/tsduck_multiplex_stream.hpp"

#include "adapters/tsduck/tsduck_event_reader.hpp"

#include <future>
#include <utility>
#include <vector>

#include "adapters/tsduck/tsduck_session.hpp"
#include "tsAbortInterface.h"
#include "tsSignalState.h"
#include "tsTSPacket.h"
#include "tsTuner.h"

namespace qvn::adapters {

namespace {

using application::TunerError;

constexpr std::size_t packets_per_read = 512;
constexpr std::chrono::seconds signal_interval{1};

std::optional<application::SignalMeasure> measure_of(const std::optional<ts::SignalState::Value>& value)
{
    if (!value) {
        return std::nullopt;
    }
    switch (value->unit) {
    case ts::SignalState::Unit::PERCENT:
        return application::SignalMeasure{value->value, application::SignalUnit::percent};
    case ts::SignalState::Unit::MDB:
        return application::SignalMeasure{value->value, application::SignalUnit::millidecibel};
    case ts::SignalState::Unit::COUNTER:
        break;
    }
    return application::SignalMeasure{value->value, application::SignalUnit::counter};
}

application::SignalReading reading_of(const ts::SignalState& state)
{
    return application::SignalReading{state.signal_locked, measure_of(state.signal_strength), measure_of(state.signal_noise_ratio)};
}

// Lets a stop request end a receive that waits for packets.
class StopRequested final : public ts::AbortInterface {
public:
    explicit StopRequested(std::stop_token token) : token_(std::move(token)) {}

    bool aborting() const override { return token_.stop_requested(); }

private:
    std::stop_token token_;
};

} // namespace

TsduckMultiplexStream::TsduckMultiplexStream(std::string device, std::chrono::milliseconds lock_wait, application::PacketFanOut& packets,
    application::GuideStore& events, application::SignalBoard& signal, std::size_t tuner)
    : device_(std::move(device)), lock_wait_(lock_wait), packets_(packets), events_(events), signal_(signal), tuner_(tuner)
{
}

TsduckMultiplexStream::~TsduckMultiplexStream()
{
    stop();
}

std::expected<void, TunerError> TsduckMultiplexStream::start(const domain::Multiplex& multiplex)
{
    stop();
    std::promise<std::expected<void, TunerError>> tuned;
    auto answer = tuned.get_future();
    // The session lives on the reading thread: on Windows its COM state belongs to that thread.
    reading_ = std::jthread([this, &multiplex, &tuned](std::stop_token stop) {
        TsduckSession session(device_, lock_wait_);
        const auto locked = session.tune(multiplex);
        tuned.set_value(locked);
        if (!locked) {
            return;
        }

        const StopRequested stop_requested(stop);
        TsduckEventReader guide(events_, [] { return std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()); });
        std::vector<ts::TSPacket> buffer(packets_per_read);
        auto next_signal = std::chrono::steady_clock::now();
        while (!stop.stop_requested()) {
            const std::size_t received = session.tuner().receive(buffer.data(), buffer.size(), &stop_requested);
            if (received == 0) {
                break;
            }
            const std::span<const std::uint8_t> read(buffer.front().b, received * ts::PKT_SIZE);
            guide.read(read);
            packets_.publish(read);
            if (std::chrono::steady_clock::now() >= next_signal) {
                next_signal = std::chrono::steady_clock::now() + signal_interval;
                ts::SignalState state;
                if (session.tuner().getSignalState(state)) {
                    signal_.publish(tuner_, reading_of(state));
                }
            }
        }
        signal_.clear(tuner_);
        packets_.close();
    });

    const auto locked = answer.get();
    if (!locked) {
        reading_.join();
    }
    return locked;
}

void TsduckMultiplexStream::stop()
{
    if (reading_.joinable()) {
        reading_.request_stop();
        reading_.join();
    }
}

} // namespace qvn::adapters