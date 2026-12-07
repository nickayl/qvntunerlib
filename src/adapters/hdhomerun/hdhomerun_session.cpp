#include "adapters/hdhomerun/hdhomerun_session.hpp"

#include <algorithm>
#include <limits>
#include <thread>
#include <utility>

#include <hdhomerun.h>

#include "adapters/hdhomerun/hdhomerun_channel.hpp"

namespace qvn::adapters {

namespace {

using application::TunerError;

class SocketRuntime final {
public:
    SocketRuntime()
    {
#if defined(_WIN32)
        WSADATA data{};
        ready_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
#endif
    }

    ~SocketRuntime()
    {
#if defined(_WIN32)
        if (ready_) {
            WSACleanup();
        }
#endif
    }

    [[nodiscard]] bool ready() const noexcept { return ready_; }

private:
    bool ready_ = true;
};

using DeviceHandle = std::unique_ptr<hdhomerun_device_t, decltype(&hdhomerun_device_destroy)>;
using DiscoveryHandle = std::unique_ptr<hdhomerun_discover_t, decltype(&hdhomerun_discover_destroy)>;

DeviceHandle make_device(const std::string& source)
{
    const bool valid = !source.empty() && source.size() < 64 && source.find('\0') == std::string::npos;
    return DeviceHandle(valid ? hdhomerun_device_create_from_str(source.c_str(), nullptr) : nullptr, hdhomerun_device_destroy);
}

} // namespace

struct HdHomeRunSession::Device {
    SocketRuntime runtime;
    DeviceHandle handle{nullptr, hdhomerun_device_destroy};
    bool locked = false;
    bool streaming = false;
};

HdHomeRunSession::HdHomeRunSession(std::string source, std::size_t index, std::chrono::milliseconds wait)
    : source_(std::move(source)), index_(index), wait_(wait)
{
}

HdHomeRunSession::~HdHomeRunSession()
{
    stop();
}

std::expected<void, TunerError> HdHomeRunSession::start(const domain::Multiplex& multiplex)
{
    stop();
    const auto channel = HdHomeRunChannel().encode(multiplex);
    if (!channel) {
        return std::unexpected(channel.error());
    }
    if (index_ > std::numeric_limits<unsigned>::max()) {
        return std::unexpected(TunerError::failed);
    }

    device_ = std::make_unique<Device>();
    if (!device_->runtime.ready()) {
        stop();
        return std::unexpected(TunerError::failed);
    }
    device_->handle = make_device(source_);
    if (!device_->handle || hdhomerun_device_set_tuner(device_->handle.get(), static_cast<unsigned>(index_)) <= 0) {
        stop();
        return std::unexpected(TunerError::failed);
    }

    const int lock = hdhomerun_device_tuner_lockkey_request(device_->handle.get(), nullptr);
    if (lock <= 0) {
        stop();
        return std::unexpected(lock == 0 ? TunerError::busy : TunerError::gone);
    }
    device_->locked = true;

    const int tuned = hdhomerun_device_set_tuner_channel(device_->handle.get(), channel->c_str());
    if (tuned <= 0) {
        stop();
        return std::unexpected(tuned == 0 ? TunerError::failed : TunerError::gone);
    }
    const auto until = std::chrono::steady_clock::now() + wait_;
    for (;;) {
        const auto reading = signal();
        if (!reading) {
            stop();
            return std::unexpected(reading.error());
        }
        if (reading->locked) {
            break;
        }
        if (std::chrono::steady_clock::now() >= until) {
            stop();
            return std::unexpected(TunerError::no_signal);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    const int streamed = hdhomerun_device_stream_start(device_->handle.get());
    if (streamed <= 0) {
        stop();
        return std::unexpected(streamed == 0 ? TunerError::failed : TunerError::gone);
    }
    device_->streaming = true;
    hdhomerun_device_stream_flush(device_->handle.get());
    return {};
}

void HdHomeRunSession::stop() noexcept
{
    if (device_) {
        if (device_->streaming) {
            hdhomerun_device_stream_stop(device_->handle.get());
        }
        if (device_->locked) {
            hdhomerun_device_tuner_lockkey_release(device_->handle.get());
        }
        device_.reset();
    }
}

std::span<const std::uint8_t> HdHomeRunSession::packets()
{
    if (!device_ || !device_->streaming) {
        return {};
    }
    std::size_t size = 0;
    const auto* bytes = hdhomerun_device_stream_recv(device_->handle.get(), 188 * 512, &size);
    return bytes && size % 188 == 0 ? std::span<const std::uint8_t>(bytes, size) : std::span<const std::uint8_t>{};
}

std::expected<application::SignalReading, TunerError> HdHomeRunSession::signal()
{
    if (!device_ || !device_->handle) {
        return std::unexpected(TunerError::gone);
    }
    hdhomerun_tuner_status_t status{};
    const int read = hdhomerun_device_get_tuner_status(device_->handle.get(), nullptr, &status);
    if (read <= 0) {
        return std::unexpected(read == 0 ? TunerError::failed : TunerError::gone);
    }
    using application::SignalMeasure;
    using application::SignalUnit;
    return application::SignalReading{status.lock_supported && status.lock_str[0] != '\0', SignalMeasure{std::min(status.signal_strength, 100u), SignalUnit::percent}, std::nullopt,
        SignalMeasure{std::min(status.signal_to_noise_quality, 100u), SignalUnit::percent}};
}

std::size_t HdHomeRunSession::count(const std::string& source)
{
    const SocketRuntime runtime;
    if (!runtime.ready()) {
        return 0;
    }
    const auto device = make_device(source);
    if (!device) {
        return 0;
    }
    const DiscoveryHandle discovery(hdhomerun_discover_create(nullptr), hdhomerun_discover_destroy);
    if (!discovery) {
        return 0;
    }
    sockaddr_storage address{};
    const auto id = hdhomerun_device_get_device_id_requested(device.get());
    int found = 0;
    if (hdhomerun_device_get_device_addr_requested(device.get(), &address)) {
        const std::uint32_t type = HDHOMERUN_DEVICE_TYPE_TUNER;
        found = hdhomerun_discover2_find_devices_targeted(discovery.get(), reinterpret_cast<const sockaddr*>(&address), &type, 1);
    } else if (id != HDHOMERUN_DEVICE_ID_WILDCARD) {
        found = hdhomerun_discover2_find_device_id_broadcast(discovery.get(), HDHOMERUN_DISCOVER_FLAGS_IPV4_GENERAL |
            HDHOMERUN_DISCOVER_FLAGS_IPV4_LOCALHOST | HDHOMERUN_DISCOVER_FLAGS_IPV6_GENERAL, id);
    }
    if (found <= 0) {
        return 0;
    }
    const auto first = hdhomerun_discover2_iter_device_first(discovery.get());
    return first ? hdhomerun_discover2_device_get_tuner_count(first) : 0;
}

} // namespace qvn::adapters
