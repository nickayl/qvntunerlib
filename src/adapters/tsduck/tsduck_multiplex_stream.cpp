#include "adapters/tsduck/tsduck_multiplex_stream.hpp"

#include <future>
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

// Lets a stop request end a receive that waits for packets.
class StopRequested final : public ts::AbortInterface {
public:
    explicit StopRequested(std::stop_token token) : token_(std::move(token)) {}

    bool aborting() const override { return token_.stop_requested(); }

private:
    std::stop_token token_;
};

} // namespace

TsduckMultiplexStream::TsduckMultiplexStream(std::string device, std::chrono::milliseconds lock_wait, application::PacketFanOut& packets)
    : device_(std::move(device)), lock_wait_(lock_wait), packets_(packets)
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
        std::vector<ts::TSPacket> buffer(packets_per_read);
        while (!stop.stop_requested()) {
            const std::size_t received = session.tuner().receive(buffer.data(), buffer.size(), &stop_requested);
            if (received == 0) {
                break;
            }
            packets_.publish({buffer.front().b, received * ts::PKT_SIZE});
        }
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