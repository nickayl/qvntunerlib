#include "adapters/tsduck/tsduck_backend.hpp"
#include "adapters/tsduck/tsduck_bridge_backend.hpp"
#include "adapters/tsduck/tsduck_c.h"
#include "adapters/tsduck/tsduck_status.hpp"
#include "adapters/native_carrier_wire.hpp"
#include "adapters/native_signal_wire.hpp"
#include "adapters/native_bridge_library.hpp"
#include "adapters/native_handle.hpp"
#include "adapters/native_diagnostic_text.hpp"
#include "adapters/tsduck/tsduck_decoding.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <spdlog/spdlog.h>
#include <limits>
#include <stdexcept>
#include <utility>

namespace qvn::adapters {
namespace {

using namespace application;

enum class NoticeMeaning { unknown_device, uncalibrated, malformed, quality_available, quality_unavailable, stream_ended, stream_failed, unknown };
using WireNotice = decltype(QVN_TD_NOTICE_BDA_UNKNOWN);
constexpr std::array notice_table{
    std::pair{QVN_TD_NOTICE_BDA_UNKNOWN, NoticeMeaning::unknown_device},
    std::pair{QVN_TD_NOTICE_BDA_UNCALIBRATED, NoticeMeaning::uncalibrated},
    std::pair{QVN_TD_NOTICE_BDA_MALFORMED, NoticeMeaning::malformed},
    std::pair{QVN_TD_NOTICE_QUALITY_AVAILABLE, NoticeMeaning::quality_available},
    std::pair{QVN_TD_NOTICE_QUALITY_UNAVAILABLE, NoticeMeaning::quality_unavailable},
    std::pair{QVN_TD_NOTICE_STREAM_ENDED, NoticeMeaning::stream_ended},
    std::pair{QVN_TD_NOTICE_STREAM_FAILED, NoticeMeaning::stream_failed},
};
std::string stream_failure_detail();
std::string no_notice_detail() { return {}; }
struct NoticeLog {
    NoticeMeaning meaning;
    spdlog::level::level_enum level;
    const char* text;
    std::string (*detail)();
};
constexpr std::array notice_logs{
    NoticeLog{NoticeMeaning::unknown_device, spdlog::level::warn, "BDA model not registered; using generic lock-only signal", &no_notice_detail},
    NoticeLog{NoticeMeaning::uncalibrated, spdlog::level::debug, "BDA model has no supported calibrated power or SNR interface", &no_notice_detail},
    NoticeLog{NoticeMeaning::malformed, spdlog::level::debug, "BDA device path contains malformed USB model identifiers", &no_notice_detail},
    NoticeLog{NoticeMeaning::quality_available, spdlog::level::info, "TSDuck SDK supports a separate signal quality measure", &no_notice_detail},
    NoticeLog{NoticeMeaning::quality_unavailable, spdlog::level::info, "TSDuck SDK does not expose a separate signal quality measure", &no_notice_detail},
    NoticeLog{NoticeMeaning::stream_ended, spdlog::level::debug, "TSDuck stream ended.", &no_notice_detail},
    NoticeLog{NoticeMeaning::stream_failed, spdlog::level::warn, "TSDuck stream failed: ", &stream_failure_detail},
};

void QVN_TD_CALL on_notice(void*, int32_t notice) noexcept
{
    const auto logger = spdlog::default_logger();
    const auto unknown = [&] {
        static std::atomic_flag reported{};
        if (!reported.test_and_set()) { SPDLOG_LOGGER_WARN(logger, "Unknown TSDuck ABI notice"); }
    };
    if (notice < QVN_TD_NOTICE_BDA_UNKNOWN || notice > QVN_TD_NOTICE_STREAM_FAILED) { unknown(); return; }
    const auto meaning = map_status(notice_table, static_cast<WireNotice>(notice), NoticeMeaning::unknown,
        [&](WireNotice) { unknown(); });
    const auto found = std::ranges::find(notice_logs, meaning, &NoticeLog::meaning);
    if (found == notice_logs.end()) { unknown(); return; }
    logger->log(found->level, "{}{}", found->text, found->detail());
}
class Bridge final {
public:
    Bridge()
    {
        version = library_.load<decltype(version)>("qvn_td_version");
        library_.require_minor("qvn_td_minor_version", QVN_TD_ABI_MINOR);
#define QVN_RESOLVE(name) name = library_.load<decltype(name)>("qvn_td_" #name)
            QVN_RESOLVE(tuner_create); QVN_RESOLVE(tuner_destroy); QVN_RESOLVE(tune); QVN_RESOLVE(services);
            QVN_RESOLVE(last_failure); QVN_RESOLVE(last_error); QVN_RESOLVE(actual_carrier); QVN_RESOLVE(discoveries); QVN_RESOLVE(set_notice_cb); QVN_RESOLVE(inventory); QVN_RESOLVE(stream_create); QVN_RESOLVE(stream_destroy);
            QVN_RESOLVE(stream_start); QVN_RESOLVE(stream_stop); QVN_RESOLVE(filter_create); QVN_RESOLVE(filter_destroy);
            QVN_RESOLVE(filter_read); QVN_RESOLVE(event_reader_create); QVN_RESOLVE(event_reader_read);
            QVN_RESOLVE(event_reader_destroy); QVN_RESOLVE(services_read);
#undef QVN_RESOLVE
            if (set_notice_cb(nullptr, on_notice) != QVN_TD_OK) {
                throw std::runtime_error("TSDuck ABI notice registration failed");
            }
    }

    ~Bridge() { (void)set_notice_cb(nullptr, nullptr); }
    Bridge(const Bridge&) = delete;
    Bridge& operator=(const Bridge&) = delete;

#define QVN_PROC(name) decltype(&qvn_td_##name) name = nullptr
    QVN_PROC(version); QVN_PROC(tuner_create); QVN_PROC(tuner_destroy); QVN_PROC(tune); QVN_PROC(services);
    QVN_PROC(last_failure); QVN_PROC(last_error); QVN_PROC(actual_carrier); QVN_PROC(discoveries); QVN_PROC(set_notice_cb); QVN_PROC(inventory); QVN_PROC(stream_create); QVN_PROC(stream_destroy);
    QVN_PROC(stream_start); QVN_PROC(stream_stop); QVN_PROC(filter_create); QVN_PROC(filter_destroy);
    QVN_PROC(filter_read); QVN_PROC(event_reader_create); QVN_PROC(event_reader_read); QVN_PROC(event_reader_destroy);
    QVN_PROC(services_read);
#undef QVN_PROC

    template<typename T = void>
    [[nodiscard]] std::string diagnostic(T* handle = nullptr) const
    {
        const qvn_td_tuner* tuner = nullptr;
        const qvn_td_stream* stream = nullptr;
        const qvn_td_filter* filter = nullptr;
        const qvn_td_event_reader* event = nullptr;
        if constexpr (std::same_as<T, qvn_td_tuner>) { tuner = handle; }
        if constexpr (std::same_as<T, qvn_td_stream>) { stream = handle; }
        if constexpr (std::same_as<T, qvn_td_filter>) { filter = handle; }
        if constexpr (std::same_as<T, qvn_td_event_reader>) { event = handle; }
        return NativeDiagnosticText().read([&](char* bytes, std::uint64_t capacity) {
            return last_error(tuner, stream, filter, event, bytes, capacity);
        });
    }

private:
    NativeBridgeLibrary library_{L"qvn_tsduck_bridge.dll", "qvn_tsduck_bridge.dll", QVN_TD_ABI_VERSION, "qvn_td_version"};
};

Bridge& bridge()
{
    static Bridge api;
    return api;
}

std::string stream_failure_detail()
{
    return bridge().diagnostic();
}

qvn_td_text as_text(const std::string& value) { return {value.data(), value.size()}; }
std::string as_string(qvn_td_text value)
{
    if (value.size == 0) { return {}; }
    return {value.data, static_cast<std::size_t>(value.size)};
}

TunerError error_of(int32_t status)
{
    return TsduckStatus().read(status, [](int32_t) {
        static std::atomic_flag reported{};
        if (!reported.test_and_set()) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "Unknown TSDuck ABI status"); }
    });
}

std::expected<void, TunerError> result_of(int32_t status)
{
    if (status == QVN_TD_OK) { return {}; }
    return std::unexpected(error_of(status));
}

uint32_t wait_of(std::chrono::milliseconds wait)
{
    if (wait.count() < 0 || wait.count() > std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument("TSDuck lock wait outside ABI range");
    }
    return static_cast<uint32_t>(wait.count());
}

template<typename T>
struct CallbackOutput {
    T value;
    bool failed = false;
};

using Services = CallbackOutput<std::vector<ScannedService>>;

void QVN_TD_CALL on_service(void* context, const qvn_td_service* each) noexcept
{
    auto& output = *static_cast<Services*>(context);
    if (output.failed) { return; }
    try {
        const auto number = domain::Lcn::from(each->lcn);
        output.value.push_back({each->network, each->transport, domain::ServiceId(each->service),
            number ? std::optional(*number) : std::nullopt, as_string(each->name)});
    } catch (...) { output.failed = true; }
}

std::expected<std::vector<ScannedService>, TunerError> services_of(Services output, int32_t status)
{
    if (output.failed) { return std::unexpected(TunerError::failed); }
    if (status != QVN_TD_OK) { return std::unexpected(error_of(status)); }
    return std::move(output.value);
}

void store_event(GuideStore& store, const qvn_td_event& event)
{
    static_cast<void>(store.put(GuideEvent{event.network, event.transport, domain::ServiceId(event.service), event.event,
        std::chrono::sys_seconds(std::chrono::seconds(event.starts)), std::chrono::seconds(event.lasts),
        as_string(event.title), as_string(event.description)},
        std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())));
}

void QVN_TD_CALL on_carrier(void* context, const qvn_td_carrier* carrier) noexcept
{
    auto& output = *static_cast<CallbackOutput<std::vector<std::shared_ptr<const domain::Multiplex>>>*>(context);
    if (output.failed) { return; }
    try { output.value.push_back(carrier_from_wire(*carrier)); }
    catch (...) { output.failed = true; }
}
class TunerProxy final : public Tuner, public CarrierDiscovery {
public:
    TunerProxy(const BackendRequest& request, bool file)
        : handle_(bridge(), bridge().tuner_create(as_text(request.source), wait_of(request.lock_wait), file ? QVN_TD_SOURCE_RECORDING : QVN_TD_SOURCE_DEVICE))
    {
        if (!handle_) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck tuner creation refused: {}.", bridge().diagnostic()); throw std::runtime_error("TSDuck tuner creation failed"); }
    }
    ~TunerProxy() override = default;

    std::expected<void, TunerError> tune(const domain::Multiplex& mux) override
    {
        CarrierWireWriter writer;
        const auto written = mux.accept(writer);
        const auto status = bridge().tune(handle_.get(), &written);
        if (status != QVN_TD_OK) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck tune refused: {}.", bridge().diagnostic(handle_.get())); }
        return result_of(status);
    }
    std::expected<std::vector<ScannedService>, TunerError> read_services() override
    {
        Services output{};
        const auto status = bridge().services(handle_.get(), &output, on_service);
        if (status != QVN_TD_OK) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck service read refused: {}.", bridge().diagnostic(handle_.get())); }
        return services_of(std::move(output), status);
    }
    std::shared_ptr<const domain::Multiplex> actual_carrier() const override
    {
        CallbackOutput<std::vector<std::shared_ptr<const domain::Multiplex>>> output{};
        const auto status = bridge().actual_carrier(handle_.get(), &output, on_carrier);
        if (status != QVN_TD_OK || output.failed || output.value.size() > 1) {
            throw std::runtime_error("TSDuck actual carrier failed");
        }
        return output.value.empty() ? nullptr : std::move(output.value.front());
    }

    std::vector<std::shared_ptr<const domain::Multiplex>> discovered_carriers() const override
    {
        CallbackOutput<std::vector<std::shared_ptr<const domain::Multiplex>>> output{};
        const auto status = bridge().discoveries(handle_.get(), &output, on_carrier);
        if (status != QVN_TD_OK || output.failed) { throw std::runtime_error("TSDuck carrier discovery failed"); }
        return std::move(output.value);
    }
private:
    NativeHandle<qvn_td_tuner, &Bridge::tuner_destroy> handle_;
};

class InventoryProxy final : public DeviceInventory {
public:
    explicit InventoryProxy(bool file) : file_(file) {}

    std::expected<std::vector<TunerDevice>, TunerError> list() const override
    {
        CallbackOutput<std::vector<TunerDevice>> output{};
        const auto status = bridge().inventory(file_ ? QVN_TD_SOURCE_RECORDING : QVN_TD_SOURCE_DEVICE, &output,
            [](void* context, qvn_td_text name, qvn_td_text detail, const qvn_td_text* systems, uint64_t count, int32_t vendor, int32_t product) noexcept {
                auto& out = *static_cast<CallbackOutput<std::vector<TunerDevice>>*>(context);
                if (out.failed) { return; }
                try {
                    TunerDevice device{as_string(name), as_string(detail), {}};
                    if (vendor >= 0 && vendor <= UINT16_MAX && product >= 0 && product <= UINT16_MAX) {
                        device.vendor_id = static_cast<uint16_t>(vendor);
                        device.product_id = static_cast<uint16_t>(product);
                    }
                    for (uint64_t at = 0; at < count; ++at) { device.systems.push_back(as_string(systems[at])); }
                    out.value.push_back(std::move(device));
                } catch (...) { out.failed = true; }
            });
        if (status != QVN_TD_OK || output.failed) {
            SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck inventory could not be read: {}.", bridge().diagnostic());
            return std::unexpected(output.failed ? TunerError::failed : error_of(status));
        }
        return std::move(output.value);
    }
private:
    bool file_;
};

class FilterProxy final : public ServiceFilter {
public:
    explicit FilterProxy(domain::ServiceId service) : handle_(bridge(), bridge().filter_create(service.value()))
    {
        if (!handle_) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck filter creation refused: {}.", bridge().diagnostic()); throw std::runtime_error("TSDuck filter creation failed"); }
    }
    ~FilterProxy() override = default;

    void filter(std::span<const uint8_t> packets, std::vector<uint8_t>& kept) override
    {
        CallbackOutput<std::vector<uint8_t>*> output{&kept};
        const auto status = bridge().filter_read(handle_.get(), packets.data(), packets.size(), &output,
            [](void* context, const uint8_t* data, uint64_t size) noexcept {
                auto& out = *static_cast<CallbackOutput<std::vector<uint8_t>*>*>(context);
                try { out.value->insert(out.value->end(), data, data + size); }
                catch (...) { out.failed = true; }
            });
        if (status != QVN_TD_OK || output.failed) { SPDLOG_LOGGER_ERROR(spdlog::default_logger(), "TSDuck packet filter refused: {}.", bridge().diagnostic(handle_.get())); throw std::runtime_error("TSDuck packet filter failed"); }
    }
private:
    NativeHandle<qvn_td_filter, &Bridge::filter_destroy> handle_;
};

class EventProxy final : public EventReading {
public:
    explicit EventProxy(GuideStore& events) : events_(events),
        handle_(bridge(), bridge().event_reader_create(this, [](void* context, const qvn_td_event* event) noexcept {
            auto& self = *static_cast<EventProxy*>(context);
            try { store_event(self.events_, *event); } catch (...) { self.failed_ = true; }
        }))
    {
        if (!handle_) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck event reader creation refused: {}.", bridge().diagnostic()); throw std::runtime_error("TSDuck event reader creation failed"); }
    }
    ~EventProxy() override = default;

    void read(std::span<const uint8_t> packets) override
    {
        failed_ = false;
        if (bridge().event_reader_read(handle_.get(), packets.data(), packets.size()) != QVN_TD_OK || failed_) {
            SPDLOG_LOGGER_ERROR(spdlog::default_logger(), "TSDuck event read refused: {}.", bridge().diagnostic(handle_.get()));
            throw std::runtime_error("TSDuck event reading failed");
        }
    }

private:
    GuideStore& events_;
    bool failed_ = false;
    NativeHandle<qvn_td_event_reader, &Bridge::event_reader_destroy> handle_;
};

class StreamProxy final : public MultiplexStream {
public:
    StreamProxy(const BackendRequest& request, bool file, PacketFanOut& packets, GuideStore& events, SignalBoard& signal, std::size_t tuner)
        : packets_(packets), events_(events), signal_(signal), tuner_(tuner),
          handle_(bridge(), bridge().stream_create(as_text(request.source), wait_of(request.lock_wait), file ? QVN_TD_SOURCE_RECORDING : QVN_TD_SOURCE_DEVICE,
              this, on_packets, on_event, on_signal, on_end))
    {
        if (!handle_) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck stream creation refused: {}.", bridge().diagnostic()); throw std::runtime_error("TSDuck stream creation failed"); }
    }

    ~StreamProxy() override = default;

    std::expected<void, TunerError> start(const domain::Multiplex& mux) override
    {
        stop();
        failed_ = false;
        CarrierWireWriter writer;
        const auto carrier = mux.accept(writer);
        const auto status = bridge().stream_start(handle_.get(), &carrier);
        if (status != QVN_TD_OK) { SPDLOG_LOGGER_WARN(spdlog::default_logger(), "TSDuck stream refused: {}.", bridge().diagnostic(handle_.get())); }
        return result_of(status);
    }

    void stop() override { bridge().stream_stop(handle_.get()); }

private:
    template<typename F>
    void deliver(F&& action) noexcept
    {
        if (failed_) { return; }
        try { action(); } catch (...) { failed_ = true; on_end(this); }
    }

    static void QVN_TD_CALL on_packets(void* context, const uint8_t* data, uint64_t size) noexcept
    {
        auto& self = *static_cast<StreamProxy*>(context);
        self.deliver([&] { self.packets_.publish({data, static_cast<std::size_t>(size)}); });
    }

    static void QVN_TD_CALL on_event(void* context, const qvn_td_event* event) noexcept
    {
        auto& self = *static_cast<StreamProxy*>(context);
        self.deliver([&] { store_event(self.events_, *event); });
    }

    static void QVN_TD_CALL on_signal(void* context, const qvn_td_signal* signal) noexcept
    {
        auto& self = *static_cast<StreamProxy*>(context);
        self.deliver([&] { self.signal_.publish(self.tuner_, SignalWire().read(*signal)); });
    }

    static void QVN_TD_CALL on_end(void* context) noexcept
    {
        auto& self = *static_cast<StreamProxy*>(context);
        try { self.signal_.clear(self.tuner_); self.packets_.close(); } catch (...) { self.failed_ = true; }
    }

    PacketFanOut& packets_;
    GuideStore& events_;
    SignalBoard& signal_;
    std::size_t tuner_;
    bool failed_ = false;
    NativeHandle<qvn_td_stream, &Bridge::stream_destroy> handle_;
};

class ReceptionProxy final : public ReceptionFactory {
public:
    ReceptionProxy(BackendRequest request, bool file, GuideStore& events, SignalBoard& signal)
        : request_(std::move(request)), file_(file), events_(events), signal_(signal) {}

    std::unique_ptr<MultiplexStream> stream(std::size_t tuner, PacketFanOut& packets) override
    {
        if (tuner != 0) { throw std::out_of_range("TSDuck tuner index"); }
        return std::make_unique<StreamProxy>(request_, file_, packets, events_, signal_, tuner);
    }
    std::unique_ptr<ServiceFilter> filter(domain::ServiceId service) override
    {
        return std::make_unique<FilterProxy>(service);
    }
private:
    BackendRequest request_;
    bool file_;
    GuideStore& events_;
    SignalBoard& signal_;
};

} // namespace

TsduckBridgeBackend::TsduckBridgeBackend(BackendRequest request) : request_(std::move(request)) { (void)bridge(); }
std::unique_ptr<Tuner> TsduckBridgeBackend::tuner(std::size_t index) const
{
    if (index != 0) { throw std::out_of_range("TSDuck tuner index"); }
    return std::make_unique<TunerProxy>(request_, false);
}
std::unique_ptr<ReceptionFactory> TsduckBridgeBackend::reception(GuideStore& events, SignalBoard& signal) const
{
    return std::make_unique<ReceptionProxy>(request_, false, events, signal);
}
std::unique_ptr<DeviceInventory> TsduckBridgeBackend::inventory() const { return std::make_unique<InventoryProxy>(false); }

TsFileBackend::TsFileBackend(BackendRequest request) : request_(std::move(request)) { (void)bridge(); }
std::unique_ptr<Tuner> TsFileBackend::tuner(std::size_t index) const
{
    if (index != 0) { throw std::out_of_range("TSDuck tuner index"); }
    return std::make_unique<TunerProxy>(request_, true);
}
std::unique_ptr<ReceptionFactory> TsFileBackend::reception(GuideStore& events, SignalBoard& signal) const
{
    return std::make_unique<ReceptionProxy>(request_, true, events, signal);
}
std::unique_ptr<DeviceInventory> TsFileBackend::inventory() const { return std::make_unique<InventoryProxy>(true); }

std::expected<std::shared_ptr<TsduckDecoding>, std::string> TsduckDecoding::open()
{
    try {
        (void)bridge();
        return std::shared_ptr<TsduckDecoding>(new TsduckDecoding());
    } catch (const std::exception& error) {
        return std::unexpected(std::string(error.what()));
    }
}
std::unique_ptr<ServiceFilter> TsduckDecoding::filter(domain::ServiceId service) const
{
    return std::make_unique<FilterProxy>(service);
}
std::unique_ptr<EventReading> TsduckDecoding::events(GuideStore& events) const
{
    return std::make_unique<EventProxy>(events);
}
std::expected<std::vector<ScannedService>, TunerError> TsduckDecoding::services(std::span<const uint8_t> packets) const
{
    Services output{};
    const auto status = bridge().services_read(packets.data(), packets.size(), &output, on_service);
    return services_of(std::move(output), status);
}

} // namespace qvn::adapters
