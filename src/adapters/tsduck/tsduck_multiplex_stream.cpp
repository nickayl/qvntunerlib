#include "adapters/tsduck/tsduck_multiplex_stream.hpp"

#include "adapters/tsduck/tsduck_event_reader.hpp"

#include <future>
#include <stdexcept>
#include <utility>
#include <vector>

#include "adapters/tsduck/tsduck_session.hpp"
#include "tsAbortInterface.h"
#include "tsTSPacket.h"
#include "tsTuner.h"

namespace qvn::adapters {

namespace {

using application::TunerError;

constexpr std::size_t packets_per_read = 512;
constexpr std::chrono::seconds signal_interval{1};

/// @brief Adapts a stop token to the TSDuck receive abort role.
class StopRequested final : public ts::AbortInterface {
public:
    explicit StopRequested(std::stop_token token) : token_(std::move(token)) {}

    bool aborting() const override { return token_.stop_requested(); }

private:
    std::stop_token token_;
};

} // namespace

TsduckMultiplexStream::TsduckMultiplexStream(std::string device, std::chrono::milliseconds lock_wait, application::PacketFanOut& packets,
    application::GuideStore& events, application::SignalBoard& signal, std::size_t tuner, std::shared_ptr<const TsduckPlatform> platform,
    std::shared_ptr<application::StreamDiagnostic> diagnostic)
    : TsduckMultiplexStream(std::move(device), lock_wait, stream_output(packets, events, signal, tuner, std::move(diagnostic)), platform)
{
}

TsduckMultiplexStream::TsduckMultiplexStream(std::string device, std::chrono::milliseconds lock_wait, StreamOutput output, std::shared_ptr<const TsduckPlatform> platform)
    : device_(std::move(device)), lock_wait_(lock_wait), output_(std::move(output)), platform_(std::move(platform))
{
    if (!platform_) { throw std::invalid_argument("platform"); }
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
    reading_ = std::jthread([this, &multiplex, tuned = std::move(tuned)](std::stop_token stop) mutable {
        bool announced = false;
        bool failed = false;
        try {
            TsduckSession session(device_, lock_wait_, *platform_);
            auto locked = session.tune(multiplex);
            if (locked) { locked = session.verify_reception(multiplex); }
            tuned.set_value(locked);
            announced = true;
            if (!locked) {
                if (output_.diagnostic) { output_.diagnostic->failed(locked.error()); }
                return;
            }

            const StopRequested stop_requested(stop);
            TsduckEventReader guide(output_.event);
            std::vector<ts::TSPacket> buffer(packets_per_read);
            auto next_signal = std::chrono::steady_clock::now();
            while (!stop.stop_requested()) {
                const std::size_t received = session.tuner().receive(buffer.data(), buffer.size(), &stop_requested);
                if (received == 0) {
                    break;
                }
                const std::span<const std::uint8_t> read(buffer.front().b, received * ts::PKT_SIZE);
                guide.read(read);
                output_.packets(read);
                if (std::chrono::steady_clock::now() >= next_signal) {
                    next_signal = std::chrono::steady_clock::now() + signal_interval;
                    if (const auto reading = session.read_signal()) {
                        output_.signal(*reading);
                    }
                }
            }
        } catch (...) {
            failed = true;
            if (!announced) {
                tuned.set_value(std::unexpected(TunerError::failed));
                if (output_.diagnostic) { output_.diagnostic->failed(TunerError::failed); }
                return;
            }
        }
        try { output_.end(); } catch (...) { failed = true; }
        if (output_.diagnostic) {
            if (failed || !stop.stop_requested()) { output_.diagnostic->failed(TunerError::failed); }
            else { output_.diagnostic->ended(); }
        }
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
