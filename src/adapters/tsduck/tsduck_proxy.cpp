#include "adapters/tsduck/tsduck_backend.hpp"
#include "adapters/tsduck/tsduck_c.h"
#include "adapters/tsduck/tsduck_decoding.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>
#include <utility>

namespace qvn::adapters {
namespace {

using namespace application;

class Bridge final {
public:
    Bridge()
    {
        std::wstring executable(32768, L'\0');
        const auto size = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (size == 0 || size >= executable.size()) { throw std::runtime_error("qvn_tsduck_bridge.dll: unavailable, expected 1"); }
        executable.resize(size);
        executable.resize(executable.find_last_of(L"\\/") + 1);
        executable += L"qvn_tsduck_bridge.dll";
        module_ = LoadLibraryExW(executable.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!module_) { throw std::runtime_error("qvn_tsduck_bridge.dll: unavailable, expected 1; Win32 error " + std::to_string(GetLastError())); }
        try {
            version = load<decltype(version)>("qvn_td_version");
            const auto actual = version();
            if (actual != 1) { throw std::runtime_error("qvn_tsduck_bridge.dll: found " + std::to_string(actual) + ", expected 1"); }
#define QVN_RESOLVE(name) name = load<decltype(name)>("qvn_td_" #name)
            QVN_RESOLVE(tuner_create); QVN_RESOLVE(tuner_destroy); QVN_RESOLVE(tune); QVN_RESOLVE(services);
            QVN_RESOLVE(last_failure); QVN_RESOLVE(inventory); QVN_RESOLVE(stream_create); QVN_RESOLVE(stream_destroy);
            QVN_RESOLVE(stream_start); QVN_RESOLVE(stream_stop); QVN_RESOLVE(filter_create); QVN_RESOLVE(filter_destroy);
            QVN_RESOLVE(filter_read); QVN_RESOLVE(event_reader_create); QVN_RESOLVE(event_reader_read);
            QVN_RESOLVE(event_reader_destroy); QVN_RESOLVE(services_read);
#undef QVN_RESOLVE
        } catch (...) { FreeLibrary(module_); throw; }
    }

    ~Bridge() { FreeLibrary(module_); }
    Bridge(const Bridge&) = delete;
    Bridge& operator=(const Bridge&) = delete;

#define QVN_PROC(name) decltype(&qvn_td_##name) name = nullptr
    QVN_PROC(version); QVN_PROC(tuner_create); QVN_PROC(tuner_destroy); QVN_PROC(tune); QVN_PROC(services);
    QVN_PROC(last_failure); QVN_PROC(inventory); QVN_PROC(stream_create); QVN_PROC(stream_destroy);
    QVN_PROC(stream_start); QVN_PROC(stream_stop); QVN_PROC(filter_create); QVN_PROC(filter_destroy);
    QVN_PROC(filter_read); QVN_PROC(event_reader_create); QVN_PROC(event_reader_read); QVN_PROC(event_reader_destroy);
    QVN_PROC(services_read);
#undef QVN_PROC

private:
    template<typename Function>
    Function load(const char* name) const
    {
        const auto address = GetProcAddress(module_, name);
        if (!address) { throw std::runtime_error(std::string("qvn_tsduck_bridge.dll: expected ABI 1, missing function ") + name); }
        // Win32 specifies GetProcAddress for typed function pointers.
        static_assert(sizeof(Function) == sizeof(address));
        return std::bit_cast<Function>(address);
    }

    HMODULE module_ = nullptr;
};

Bridge& bridge()
{
    static Bridge api;
    return api;
}

qvn_td_text as_text(const std::string& value) { return {value.data(), value.size()}; }
std::string as_string(qvn_td_text value)
{
    if (value.size == 0) { return {}; }
    return {value.data, static_cast<std::size_t>(value.size)};
}

TunerError error_of(int32_t status)
{
    switch (status) {
    case QVN_TD_BUSY: return TunerError::busy;
    case QVN_TD_NO_SIGNAL: return TunerError::no_signal;
    case QVN_TD_GONE: return TunerError::gone;
    case QVN_TD_FAILED: return TunerError::failed;
    }
    return TunerError::failed;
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

class CarrierWriter final : public domain::MultiplexVisitor<qvn_td_carrier> {
public:
    qvn_td_carrier visit(const domain::TerrestrialMultiplex& mux) override
    {
        return {mux.frequency().hertz(), mux.bandwidth_hertz(), 0, QVN_TD_TERRESTRIAL,
            mux.plp() ? static_cast<int32_t>(mux.plp()->value()) : -1, 0, 0};
    }
    qvn_td_carrier visit(const domain::CableMultiplex& mux) override
    {
        return {mux.frequency().hertz(), 0, mux.symbol_rate(), QVN_TD_CABLE, -1, 0, 0};
    }
    qvn_td_carrier visit(const domain::SatelliteMultiplex& mux) override
    {
        return {mux.frequency().hertz(), 0, mux.symbol_rate(), QVN_TD_SATELLITE, -1,
            static_cast<int32_t>(mux.polarisation()), mux.second_generation() ? 1 : 0};
    }
    qvn_td_carrier visit(const domain::AtscMultiplex& mux) override
    {
        return {mux.frequency().hertz(), 0, 0, QVN_TD_ATSC, -1, 0, 0};
    }
};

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
    store.put(GuideEvent{event.network, event.transport, domain::ServiceId(event.service), event.event,
        std::chrono::sys_seconds(std::chrono::seconds(event.starts)), std::chrono::seconds(event.lasts),
        as_string(event.title), as_string(event.description)},
        std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
}

std::optional<SignalMeasure> measure_of(const qvn_td_measure& measure)
{
    switch (measure.unit) {
    case QVN_TD_COUNTER: return SignalMeasure{measure.value, SignalUnit::counter};
    case QVN_TD_PERCENT: return SignalMeasure{measure.value, SignalUnit::percent};
    case QVN_TD_MILLIDECIBEL: return SignalMeasure{measure.value, SignalUnit::millidecibel};
    case QVN_TD_ABSENT: return std::nullopt;
    }
    return std::nullopt;
}

class TunerProxy final : public Tuner {
public:
    TunerProxy(const BackendRequest& request, bool file)
        : handle_(bridge().tuner_create(as_text(request.source), wait_of(request.lock_wait), file ? QVN_TD_SOURCE_RECORDING : QVN_TD_SOURCE_DEVICE))
    {
        if (!handle_) { throw std::runtime_error("TSDuck tuner creation failed"); }
    }
    ~TunerProxy() override { bridge().tuner_destroy(handle_); }

    std::expected<void, TunerError> tune(const domain::Multiplex& mux) override
    {
        CarrierWriter writer;
        const auto written = mux.accept(writer);
        return result_of(bridge().tune(handle_, &written));
    }
    std::expected<std::vector<ScannedService>, TunerError> read_services() override
    {
        Services output{};
        const auto status = bridge().services(handle_, &output, on_service);
        return services_of(std::move(output), status);
    }
private:
    qvn_td_tuner* handle_;
};

class InventoryProxy final : public DeviceInventory {
public:
    explicit InventoryProxy(bool file) : file_(file) {}

    std::vector<TunerDevice> list() const override
    {
        CallbackOutput<std::vector<TunerDevice>> output{};
        const auto status = bridge().inventory(file_ ? QVN_TD_SOURCE_RECORDING : QVN_TD_SOURCE_DEVICE, &output,
            [](void* context, qvn_td_text name, qvn_td_text detail, const qvn_td_text* systems, uint64_t count) noexcept {
                auto& out = *static_cast<CallbackOutput<std::vector<TunerDevice>>*>(context);
                if (out.failed) { return; }
                try {
                    TunerDevice device{as_string(name), as_string(detail), {}};
                    for (uint64_t at = 0; at < count; ++at) { device.systems.push_back(as_string(systems[at])); }
                    out.value.push_back(std::move(device));
                } catch (...) { out.failed = true; }
            });
        return status == QVN_TD_OK && !output.failed ? std::move(output.value) : std::vector<TunerDevice>{};
    }
private:
    bool file_;
};

class FilterProxy final : public ServiceFilter {
public:
    explicit FilterProxy(domain::ServiceId service) : handle_(bridge().filter_create(service.value()))
    {
        if (!handle_) { throw std::runtime_error("TSDuck filter creation failed"); }
    }
    ~FilterProxy() override { bridge().filter_destroy(handle_); }

    void filter(std::span<const uint8_t> packets, std::vector<uint8_t>& kept) override
    {
        CallbackOutput<std::vector<uint8_t>*> output{&kept};
        const auto status = bridge().filter_read(handle_, packets.data(), packets.size(), &output,
            [](void* context, const uint8_t* data, uint64_t size) noexcept {
                auto& out = *static_cast<CallbackOutput<std::vector<uint8_t>*>*>(context);
                try { out.value->insert(out.value->end(), data, data + size); }
                catch (...) { out.failed = true; }
            });
        if (status != QVN_TD_OK || output.failed) { throw std::runtime_error("TSDuck packet filter failed"); }
    }
private:
    qvn_td_filter* handle_;
};

class EventProxy final : public EventReading {
public:
    explicit EventProxy(GuideStore& events) : events_(events),
        handle_(bridge().event_reader_create(this, [](void* context, const qvn_td_event* event) noexcept {
            auto& self = *static_cast<EventProxy*>(context);
            try { store_event(self.events_, *event); } catch (...) { self.failed_ = true; }
        }))
    {
        if (!handle_) { throw std::runtime_error("TSDuck event reader creation failed"); }
    }
    ~EventProxy() override { bridge().event_reader_destroy(handle_); }

    void read(std::span<const uint8_t> packets) override
    {
        failed_ = false;
        if (bridge().event_reader_read(handle_, packets.data(), packets.size()) != QVN_TD_OK || failed_) {
            throw std::runtime_error("TSDuck event reading failed");
        }
    }

private:
    GuideStore& events_;
    bool failed_ = false;
    qvn_td_event_reader* handle_;
};

class StreamProxy final : public MultiplexStream {
public:
    StreamProxy(const BackendRequest& request, bool file, PacketFanOut& packets, GuideStore& events, SignalBoard& signal, std::size_t tuner)
        : packets_(packets), events_(events), signal_(signal), tuner_(tuner),
          handle_(bridge().stream_create(as_text(request.source), wait_of(request.lock_wait), file ? QVN_TD_SOURCE_RECORDING : QVN_TD_SOURCE_DEVICE,
              this, on_packets, on_event, on_signal, on_end))
    {
        if (!handle_) { throw std::runtime_error("TSDuck stream creation failed"); }
    }

    ~StreamProxy() override { bridge().stream_destroy(handle_); }

    std::expected<void, TunerError> start(const domain::Multiplex& mux) override
    {
        stop();
        failed_ = false;
        CarrierWriter writer;
        const auto carrier = mux.accept(writer);
        return result_of(bridge().stream_start(handle_, &carrier));
    }

    void stop() override { bridge().stream_stop(handle_); }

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
        self.deliver([&] { self.signal_.publish(self.tuner_, {signal->locked != 0,
            measure_of(signal->strength), measure_of(signal->ratio)}); });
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
    qvn_td_stream* handle_;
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

TsduckBackend::TsduckBackend(BackendRequest request) : request_(std::move(request)) { (void)bridge(); }
std::unique_ptr<Tuner> TsduckBackend::tuner(std::size_t index) const
{
    if (index != 0) { throw std::out_of_range("TSDuck tuner index"); }
    return std::make_unique<TunerProxy>(request_, false);
}
std::unique_ptr<ReceptionFactory> TsduckBackend::reception(GuideStore& events, SignalBoard& signal) const
{
    return std::make_unique<ReceptionProxy>(request_, false, events, signal);
}
std::unique_ptr<DeviceInventory> TsduckBackend::inventory() const { return std::make_unique<InventoryProxy>(false); }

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
