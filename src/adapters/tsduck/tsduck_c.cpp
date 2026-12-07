#include "adapters/tsduck/tsduck_c.h"
#include "adapters/tsduck/tsduck_carrier_wire.hpp"
#include "adapters/bda/bda_vendor_extensions.hpp"

#include <chrono>
#include <filesystem>
#include <string_view>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "adapters/tsduck/ts_file_reception.hpp"
#include "adapters/tsduck/ts_file_tuner.hpp"
#include "adapters/tsduck/tsduck_device_inventory.hpp"
#include "adapters/tsduck/tsduck_event_reader.hpp"
#include "adapters/tsduck/tsduck_multiplex_stream.hpp"
#include "adapters/tsduck/tsduck_service_filter.hpp"
#include "adapters/tsduck/tsduck_tuner.hpp"

using namespace qvn;

struct qvn_td_tuner {
    std::unique_ptr<application::Tuner> value;
    std::string_view diagnostic{};
};
struct qvn_td_stream { std::unique_ptr<application::MultiplexStream> value; };
struct qvn_td_filter { adapters::TsduckServiceFilter value; };
struct qvn_td_event_reader { adapters::TsduckEventReader value; };

namespace {

struct BridgeComposition {
    adapters::BdaVendorExtensions registry;
    std::unique_ptr<adapters::TsduckPlatform> platform = adapters::TsduckPlatform::create(registry);
};
BridgeComposition bridge_composition;

template<typename F>
int32_t call(F&& operation) noexcept
{
    try { return operation(); } catch (...) { return QVN_TD_FAILED; }
}

template<typename F>
int32_t call_tuner(qvn_td_tuner* handle, F&& operation) noexcept
{
    if (!handle) { return QVN_TD_FAILED; }
    handle->diagnostic = {};
    try {
        const auto result = operation();
        if (result == QVN_TD_OK) { return result; }
        if (const auto* native = dynamic_cast<const adapters::TsduckTuner*>(handle->value.get());
            native && !native->last_failure().empty()) {
            handle->diagnostic = native->last_failure();
        } else {
            switch (result) {
            case QVN_TD_BUSY: handle->diagnostic = "tuner.busy"; break;
            case QVN_TD_NO_SIGNAL: handle->diagnostic = "tuner.no_signal"; break;
            case QVN_TD_GONE: handle->diagnostic = "tuner.gone"; break;
            case QVN_TD_FAILED: handle->diagnostic = "tuner.failed"; break;
            case QVN_TD_PLP_REQUIRED: handle->diagnostic = "tuner.plp_required"; break;
            case QVN_TD_PLP_UNSUPPORTED: handle->diagnostic = "tuner.plp_unsupported"; break;
            default: handle->diagnostic = "tuner.unknown"; break;
            }
        }
        return result;
    } catch (const std::exception&) {
        handle->diagnostic = "tuner.invalid_request";
        return QVN_TD_FAILED;
    } catch (...) {
        handle->diagnostic = "tuner.failed";
        return QVN_TD_FAILED;
    }
}
template<typename T, typename F>
T* create(F&& operation) noexcept
{
    try { return operation(); } catch (...) { return nullptr; }
}

int32_t status(application::TunerError error)
{
    switch (error) {
    case application::TunerError::busy: return QVN_TD_BUSY;
    case application::TunerError::no_signal: return QVN_TD_NO_SIGNAL;
    case application::TunerError::gone: return QVN_TD_GONE;
    case application::TunerError::failed: return QVN_TD_FAILED;
    case application::TunerError::plp_required: return QVN_TD_PLP_REQUIRED;
    case application::TunerError::plp_unsupported: return QVN_TD_PLP_UNSUPPORTED;
    }
    return QVN_TD_FAILED;
}

std::string text(qvn_td_text value)
{
    if ((!value.data && value.size != 0) || value.size > 1024u * 1024u) {
        throw std::invalid_argument("text");
    }
    return value.size == 0 ? std::string{} : std::string(value.data, static_cast<std::size_t>(value.size));
}

qvn_td_text text(const std::string& value) noexcept { return {value.data(), value.size()}; }

std::filesystem::path file_path(const std::string& source)
{
    return std::filesystem::path(std::u8string(source.begin(), source.end()));
}

std::span<const uint8_t> packet_span(const uint8_t* data, uint64_t size)
{
    if ((!data && size != 0) || size > 128u * 1024u * 1024u || size % 188 != 0) {
        throw std::invalid_argument("packets");
    }
    return {data, static_cast<std::size_t>(size)};
}

int32_t services(const std::expected<std::vector<application::ScannedService>, application::TunerError>& listed,
    void* context, qvn_td_services_cb callback)
{
    if (!listed) { return status(listed.error()); }
    for (const auto& each : *listed) {
        const qvn_td_service value{each.original_network, each.transport_stream, each.service.value(),
            each.lcn ? static_cast<int32_t>(each.lcn->value()) : -1, text(each.name)};
        callback(context, &value);
    }
    return QVN_TD_OK;
}

void event_to(const application::GuideEvent& event, void* context, qvn_td_event_cb callback)
{
    const qvn_td_event value{event.original_network, event.transport_stream, event.service.value(), event.event,
        event.starts.time_since_epoch().count(), event.lasts.count(), text(event.title), text(event.description)};
    callback(context, &value);
}

qvn_td_measure measure_of(const std::optional<application::SignalMeasure>& measure)
{
    if (!measure) { return {0, QVN_TD_ABSENT}; }
    switch (measure->unit) {
    case application::SignalUnit::counter: return {measure->value, QVN_TD_COUNTER};
    case application::SignalUnit::percent: return {measure->value, QVN_TD_PERCENT};
    case application::SignalUnit::millidecibel: return {measure->value, QVN_TD_MILLIDECIBEL};
    }
    return {0, QVN_TD_ABSENT};
}

} // namespace

uint32_t QVN_TD_CALL qvn_td_version(void) { return QVN_TD_ABI_VERSION; }

int32_t QVN_TD_CALL qvn_td_set_notice_cb(void* context, qvn_td_notice_cb callback)
{
    return call([&]() -> int32_t {
        if (!callback) {
            bridge_composition.registry.set_notice({});
        } else {
            bridge_composition.registry.set_notice([=](adapters::BdaNotice notice) {
                switch (notice) {
                case adapters::BdaNotice::unknown_device: callback(context, QVN_TD_NOTICE_BDA_UNKNOWN); break;
                case adapters::BdaNotice::uncalibrated_measure: callback(context, QVN_TD_NOTICE_BDA_UNCALIBRATED); break;
                case adapters::BdaNotice::malformed_id: callback(context, QVN_TD_NOTICE_BDA_MALFORMED); break;
                }
            });
            callback(context, bridge_composition.platform->supports_quality() ? QVN_TD_NOTICE_QUALITY_AVAILABLE
                : QVN_TD_NOTICE_QUALITY_UNAVAILABLE);
        }
        return QVN_TD_OK;
    });
}

qvn_td_tuner* QVN_TD_CALL qvn_td_tuner_create(qvn_td_text source, uint32_t wait_ms, int32_t source_kind)
{
    return create<qvn_td_tuner>([&] {
        auto named = text(source);
        std::unique_ptr<application::Tuner> tuner;
        if (source_kind == QVN_TD_SOURCE_RECORDING) { tuner = std::make_unique<adapters::TsFileTuner>(file_path(named)); }
        else if (source_kind == QVN_TD_SOURCE_DEVICE) { tuner = std::make_unique<adapters::TsduckTuner>(std::move(named), std::chrono::milliseconds(wait_ms), *bridge_composition.platform); }
        else { return static_cast<qvn_td_tuner*>(nullptr); }
        return new qvn_td_tuner{std::move(tuner)};
    });
}

void QVN_TD_CALL qvn_td_tuner_destroy(qvn_td_tuner* handle) { delete handle; }

int32_t QVN_TD_CALL qvn_td_tune(qvn_td_tuner* handle, const qvn_td_carrier* value)
{
    return call_tuner(handle, [&]() -> int32_t {
        if (!value) { throw std::invalid_argument("carrier"); }
        const auto result = handle->value->tune(*adapters::carrier_from_wire(*value));
        return result ? QVN_TD_OK : status(result.error());
    });
}

int32_t QVN_TD_CALL qvn_td_services(qvn_td_tuner* handle, void* context, qvn_td_services_cb callback)
{
    return call_tuner(handle, [&]() -> int32_t {
        if (!callback) { throw std::invalid_argument("callback"); }
        return services(handle->value->read_services(), context, callback);
    });
}

int32_t QVN_TD_CALL qvn_td_actual_carrier(qvn_td_tuner* handle, void* context, qvn_td_carrier_cb callback)
{
    return call([&]() -> int32_t {
        if (!handle || !callback) { return QVN_TD_FAILED; }
        if (const auto* discovery = dynamic_cast<const application::CarrierDiscovery*>(handle->value.get())) {
            if (const auto actual = discovery->actual_carrier()) {
                adapters::CarrierWireWriter writer;
                const auto wire = actual->accept(writer);
                callback(context, &wire);
            }
        }
        return QVN_TD_OK;
    });
}

int32_t QVN_TD_CALL qvn_td_discoveries(qvn_td_tuner* handle, void* context, qvn_td_carrier_cb callback)
{
    return call([&]() -> int32_t {
        if (!handle || !callback) { return QVN_TD_FAILED; }
        if (const auto* discovery = dynamic_cast<const application::CarrierDiscovery*>(handle->value.get())) {
            adapters::CarrierWireWriter writer;
            for (const auto& each : discovery->discovered_carriers()) {
                if (!each) { continue; }
                const auto wire = each->accept(writer);
                callback(context, &wire);
            }
        }
        return QVN_TD_OK;
    });
}
qvn_td_text QVN_TD_CALL qvn_td_last_failure(qvn_td_tuner* handle)
{
    return handle ? qvn_td_text{handle->diagnostic.data(), handle->diagnostic.size()} : qvn_td_text{nullptr, 0};
}

int32_t QVN_TD_CALL qvn_td_inventory(int32_t source_kind, void* context, qvn_td_device_cb callback)
{
    return call([&]() -> int32_t {
        if (!callback || (source_kind != QVN_TD_SOURCE_DEVICE && source_kind != QVN_TD_SOURCE_RECORDING)) { return QVN_TD_FAILED; }
        const auto listed = source_kind == QVN_TD_SOURCE_RECORDING ? adapters::TsFileInventory().list() : adapters::TsduckDeviceInventory(*bridge_composition.platform).list();
        for (const auto& device : listed) {
            std::vector<qvn_td_text> systems;
            for (const auto& system : device.systems) { systems.push_back(text(system)); }
            callback(context, text(device.name), text(device.detail), systems.data(), systems.size(),
                device.vendor_id ? static_cast<int32_t>(*device.vendor_id) : -1,
                device.product_id ? static_cast<int32_t>(*device.product_id) : -1);
        }
        return QVN_TD_OK;
    });
}

qvn_td_stream* QVN_TD_CALL qvn_td_stream_create(qvn_td_text source, uint32_t wait_ms, int32_t source_kind, void* context,
    qvn_td_packets_cb packets, qvn_td_event_cb events, qvn_td_signal_cb signal, qvn_td_end_cb end)
{
    return create<qvn_td_stream>([&] {
        if (!packets || !events || !signal || !end) { return static_cast<qvn_td_stream*>(nullptr); }
        adapters::StreamOutput output{
            [=](std::span<const uint8_t> read) { packets(context, read.data(), read.size()); },
            [=](application::GuideEvent event) { event_to(event, context, events); },
            [=](const application::SignalReading& reading) {
                const qvn_td_signal value{reading.locked ? 1 : 0, measure_of(reading.strength), measure_of(reading.noise_ratio), measure_of(reading.quality)};
                signal(context, &value);
            },
            [=] { end(context); }
        };
        auto named = text(source);
        std::unique_ptr<application::MultiplexStream> stream;
        if (source_kind == QVN_TD_SOURCE_RECORDING) { stream = std::make_unique<adapters::TsFileMultiplexStream>(file_path(named), std::move(output)); }
        else if (source_kind == QVN_TD_SOURCE_DEVICE) { stream = std::make_unique<adapters::TsduckMultiplexStream>(std::move(named),
            std::chrono::milliseconds(wait_ms), std::move(output), *bridge_composition.platform); }
        else { return static_cast<qvn_td_stream*>(nullptr); }
        return new qvn_td_stream{std::move(stream)};
    });
}

void QVN_TD_CALL qvn_td_stream_destroy(qvn_td_stream* handle) { delete handle; }

int32_t QVN_TD_CALL qvn_td_stream_start(qvn_td_stream* handle, const qvn_td_carrier* value)
{
    return call([&]() -> int32_t {
        if (!handle || !value) { return QVN_TD_FAILED; }
        const auto result = handle->value->start(*adapters::carrier_from_wire(*value));
        return result ? QVN_TD_OK : status(result.error());
    });
}

void QVN_TD_CALL qvn_td_stream_stop(qvn_td_stream* handle)
{
    if (handle) { try { handle->value->stop(); } catch (...) {} }
}

qvn_td_filter* QVN_TD_CALL qvn_td_filter_create(uint16_t service)
{
    return create<qvn_td_filter>([&] { return new qvn_td_filter{adapters::TsduckServiceFilter(domain::ServiceId(service))}; });
}

void QVN_TD_CALL qvn_td_filter_destroy(qvn_td_filter* handle) { delete handle; }

int32_t QVN_TD_CALL qvn_td_filter_read(qvn_td_filter* handle, const uint8_t* data, uint64_t size, void* context, qvn_td_packets_cb callback)
{
    return call([&]() -> int32_t {
        if (!handle || !callback) { return QVN_TD_FAILED; }
        std::vector<uint8_t> kept;
        handle->value.filter(packet_span(data, size), kept);
        if (!kept.empty()) { callback(context, kept.data(), kept.size()); }
        return QVN_TD_OK;
    });
}

qvn_td_event_reader* QVN_TD_CALL qvn_td_event_reader_create(void* context, qvn_td_event_cb callback)
{
    return create<qvn_td_event_reader>([=] {
        if (!callback) { return static_cast<qvn_td_event_reader*>(nullptr); }
        return new qvn_td_event_reader{adapters::TsduckEventReader([=](application::GuideEvent event) {
            event_to(event, context, callback);
        })};
    });
}

int32_t QVN_TD_CALL qvn_td_event_reader_read(qvn_td_event_reader* handle, const uint8_t* data, uint64_t size)
{
    return call([&]() -> int32_t {
        if (!handle) { return QVN_TD_FAILED; }
        handle->value.read(packet_span(data, size));
        return QVN_TD_OK;
    });
}

void QVN_TD_CALL qvn_td_event_reader_destroy(qvn_td_event_reader* handle) { delete handle; }

int32_t QVN_TD_CALL qvn_td_services_read(const uint8_t* data, uint64_t size, void* context, qvn_td_services_cb callback)
{
    return call([&]() -> int32_t {
        if (!callback) { return QVN_TD_FAILED; }
        return services(adapters::TsFileTuner::services(packet_span(data, size)), context, callback);
    });
}
