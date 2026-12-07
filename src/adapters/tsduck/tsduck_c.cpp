#include "adapters/tsduck/tsduck_c.h"
#include "adapters/tsduck/tsduck_status.hpp"
#include "adapters/native_carrier_wire.hpp"
#include "adapters/native_signal_wire.hpp"
#include "adapters/bounded_diagnostic.hpp"
#include "adapters/bda/bda_vendor_extensions.hpp"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <string_view>
#include <memory>
#include <mutex>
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
    application::CarrierDiscovery* discovery;
    std::function<std::string_view()> failure;
    adapters::BoundedDiagnostic<256> diagnostic;
};
struct qvn_td_stream {
    std::unique_ptr<application::MultiplexStream> value;
    adapters::BoundedDiagnostic<256> diagnostic;
};
struct qvn_td_filter {
    adapters::TsduckServiceFilter value;
    adapters::BoundedDiagnostic<256> diagnostic;
};
struct qvn_td_event_reader {
    adapters::TsduckEventReader value;
    adapters::BoundedDiagnostic<256> diagnostic;
};

namespace {

using Diagnostic = adapters::BoundedDiagnostic<256>;
thread_local Diagnostic create_error;
class BridgeStreamDiagnostic;
thread_local const BridgeStreamDiagnostic* dispatching_notice = nullptr;

/// @brief Forwards stream outcomes to the registered ABI notice callback.
class BridgeStreamDiagnostic final : public application::StreamDiagnostic {
public:
    /// @brief Replaces the notice recipient.
    /// @param context The caller context.
    /// @param callback The recipient, or null to clear it.
    void set(void* context, qvn_td_notice_cb callback)
    {
        if (dispatching_notice == this) { throw std::invalid_argument("reentrant notice registration"); }
        std::unique_lock lock(mutex_);
        callback_ = nullptr;
        drained_.wait(lock, [this] { return in_flight_ == 0; });
        context_ = context;
        callback_ = callback;
        failure_.clear();
    }

    /// @brief Forwards one notice.
    /// @param value The ABI notice.
    void publish(int32_t value) noexcept
    {
        try {
            qvn_td_notice_cb callback;
            void* context;
            {
                const std::scoped_lock lock(mutex_);
                callback = callback_;
                context = context_;
                if (callback) { ++in_flight_; }
            }
            if (callback) {
                const auto* previous = dispatching_notice;
                dispatching_notice = this;
                try { callback(context, value); } catch (...) { failure_.set("bridge.notice_failed"); }
                dispatching_notice = previous;
                {
                    const std::scoped_lock lock(mutex_);
                    --in_flight_;
                }
                drained_.notify_all();
            }
        } catch (...) {
            failure_.set("bridge.notice_failed");
        }
    }

    /// @brief Copies the last callback failure.
    /// @param destination The buffer, or null to query its size.
    /// @param capacity The buffer capacity.
    /// @return The byte count.
    [[nodiscard]] uint64_t failure(char* destination, uint64_t capacity) const noexcept { return failure_.copy(destination, capacity); }

    /// @inheritdoc
    void ended() noexcept override { publish(QVN_TD_NOTICE_STREAM_ENDED); }
    /// @inheritdoc
    void failed(application::TunerError reason) noexcept override
    {
        create_error.set(application::code_of(reason));
        publish(QVN_TD_NOTICE_STREAM_FAILED);
    }

private:
    std::mutex mutex_;
    std::condition_variable drained_;
    std::size_t in_flight_ = 0;
    void* context_ = nullptr;
    qvn_td_notice_cb callback_ = nullptr;
    adapters::BoundedDiagnostic<256> failure_;
};

struct BridgeComposition {
    adapters::BdaVendorExtensions registry;
    std::shared_ptr<const adapters::TsduckPlatform> platform = adapters::TsduckPlatform::create(registry);
    std::shared_ptr<BridgeStreamDiagnostic> diagnostic = std::make_shared<BridgeStreamDiagnostic>();
};
BridgeComposition bridge_composition;

std::string_view status_text(int32_t result) noexcept
{
    if (result == QVN_TD_OK) { return {}; }
    if (result == QVN_TD_INVALID_REQUEST) { return "tuner.invalid_request"; }
    bool unknown = false;
    const auto error = adapters::TsduckStatus().read(result, [&](int32_t) { unknown = true; });
    return unknown ? "tuner.unknown" : application::code_of(error);
}

template<typename F>
int32_t call(Diagnostic& diagnostic, F&& operation) noexcept
{
    diagnostic.clear();
    try {
        const auto result = operation();
        if (result != QVN_TD_OK && diagnostic.view().empty()) {
            diagnostic.set(status_text(result));
        }
        return result;
    } catch (const std::invalid_argument& error) {
        diagnostic.set(error.what());
        return QVN_TD_INVALID_REQUEST;
    } catch (const std::exception& error) {
        diagnostic.set(error.what());
        return QVN_TD_FAILED;
    } catch (...) {
        diagnostic.set("bridge.unknown_failure");
        return QVN_TD_FAILED;
    }
}

template<typename F>
int32_t call(F&& operation) noexcept
{
    return call(create_error, std::forward<F>(operation));
}

template<typename T, typename F>
int32_t call(T* handle, F&& operation) noexcept
{
    if (!handle) {
        create_error.set("bridge.invalid_handle");
        return QVN_TD_FAILED;
    }
    return call(handle->diagnostic, std::forward<F>(operation));
}

template<typename F>
int32_t call_tuner(qvn_td_tuner* handle, F&& operation) noexcept
{
    return call(handle, [&] {
        const auto result = operation();
        if (result != QVN_TD_OK && handle->failure) {
            handle->diagnostic.set(handle->failure());
        }
        return result;
    });
}

template<typename T, typename F>
T* create(F&& operation) noexcept
{
    // Nested call wrappers trigger an MSVC internal compiler error.
    create_error.clear();
    try {
        T* value = operation();
        if (!value) { create_error.set("tuner.invalid_request"); }
        return value;
    } catch (const std::invalid_argument& error) {
        create_error.set(error.what());
    } catch (const std::exception& error) {
        create_error.set(error.what());
    } catch (...) {
        create_error.set("bridge.unknown_failure");
    }
    return nullptr;
}

int32_t status(application::TunerError error)
{
    return adapters::TsduckStatus().write(error, [](application::TunerError) { create_error.set("tuner.unknown"); });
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

} // namespace

uint32_t QVN_TD_CALL qvn_td_version(void) { return QVN_TD_ABI_VERSION; }
uint32_t QVN_TD_CALL qvn_td_minor_version(void) { return QVN_TD_ABI_MINOR; }

int32_t QVN_TD_CALL qvn_td_set_notice_cb(void* context, qvn_td_notice_cb callback)
{
    return call([&]() -> int32_t {
        bridge_composition.diagnostic->set(context, callback);
        if (!callback) {
            bridge_composition.registry.set_notice({});
        } else {
            bridge_composition.registry.set_notice([sink = bridge_composition.diagnostic](adapters::BdaNotice notice) {
                const auto wire = adapters::TsduckStatus().notice(notice, [](adapters::BdaNotice) {});
                sink->publish(wire);
            });
            bridge_composition.diagnostic->publish(bridge_composition.platform->supports_quality() ? QVN_TD_NOTICE_QUALITY_AVAILABLE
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
        application::CarrierDiscovery* discovery = nullptr;
        std::function<std::string_view()> failure;
        if (source_kind == QVN_TD_SOURCE_RECORDING) {
            tuner = std::make_unique<adapters::TsFileTuner>(file_path(named));
        } else if (source_kind == QVN_TD_SOURCE_DEVICE) {
            auto native = std::make_unique<adapters::TsduckTuner>(std::move(named), std::chrono::milliseconds(wait_ms), bridge_composition.platform);
            discovery = native.get();
            failure = [borrowed = native.get()]() -> std::string_view { return borrowed->last_failure(); };
            tuner = std::move(native);
        } else {
            return static_cast<qvn_td_tuner*>(nullptr);
        }
        return new qvn_td_tuner{std::move(tuner), discovery, std::move(failure), {}};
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
    return call(handle, [&]() -> int32_t {
        if (!callback) { throw std::invalid_argument("callback"); }
        if (const auto* discovery = handle->discovery) {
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
    return call(handle, [&]() -> int32_t {
        if (!callback) { throw std::invalid_argument("callback"); }
        if (const auto* discovery = handle->discovery) {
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
    if (!handle) { return {nullptr, 0}; }
    const auto diagnostic = handle->diagnostic.view();
    return {diagnostic.data(), diagnostic.size()};
}

uint64_t QVN_TD_CALL qvn_td_last_error(const qvn_td_tuner* tuner, const qvn_td_stream* stream,
    const qvn_td_filter* filter, const qvn_td_event_reader* event, char* destination, uint64_t capacity)
{
    const auto count = static_cast<unsigned>(tuner != nullptr) + static_cast<unsigned>(stream != nullptr) +
        static_cast<unsigned>(filter != nullptr) + static_cast<unsigned>(event != nullptr);
    if (count > 1) { return 0; }
    if (count == 0 && create_error.view().empty()) { return bridge_composition.diagnostic->failure(destination, capacity); }
    const Diagnostic* diagnostic = &create_error;
    if (tuner) { diagnostic = &tuner->diagnostic; }
    if (stream) { diagnostic = &stream->diagnostic; }
    if (filter) { diagnostic = &filter->diagnostic; }
    if (event) { diagnostic = &event->diagnostic; }
    return diagnostic->copy(destination, capacity);
}

int32_t QVN_TD_CALL qvn_td_inventory(int32_t source_kind, void* context, qvn_td_device_cb callback)
{
    return call([&]() -> int32_t {
        if (!callback || (source_kind != QVN_TD_SOURCE_DEVICE && source_kind != QVN_TD_SOURCE_RECORDING)) { throw std::invalid_argument("inventory request"); }
        const auto listed = source_kind == QVN_TD_SOURCE_RECORDING ? adapters::TsFileInventory().list() : adapters::TsduckDeviceInventory(bridge_composition.platform).list();
        if (!listed) { create_error.set("tuner.inventory_failed"); return status(listed.error()); }
        for (const auto& device : *listed) {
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
                const qvn_td_signal value = adapters::SignalWire().write(reading);
                signal(context, &value);
            },
            [=] { end(context); },
            bridge_composition.diagnostic
        };
        auto named = text(source);
        std::unique_ptr<application::MultiplexStream> stream;
        if (source_kind == QVN_TD_SOURCE_RECORDING) { stream = std::make_unique<adapters::TsFileMultiplexStream>(file_path(named), std::move(output)); }
        else if (source_kind == QVN_TD_SOURCE_DEVICE) { stream = std::make_unique<adapters::TsduckMultiplexStream>(std::move(named),
            std::chrono::milliseconds(wait_ms), std::move(output), bridge_composition.platform); }
        else { return static_cast<qvn_td_stream*>(nullptr); }
        return new qvn_td_stream{std::move(stream), {}};
    });
}

void QVN_TD_CALL qvn_td_stream_destroy(qvn_td_stream* handle) { delete handle; }

int32_t QVN_TD_CALL qvn_td_stream_start(qvn_td_stream* handle, const qvn_td_carrier* value)
{
    return call(handle, [&]() -> int32_t {
        if (!value) { throw std::invalid_argument("carrier"); }
        const auto result = handle->value->start(*adapters::carrier_from_wire(*value));
        return result ? QVN_TD_OK : status(result.error());
    });
}

void QVN_TD_CALL qvn_td_stream_stop(qvn_td_stream* handle)
{
    if (handle) {
        static_cast<void>(call(handle, [&]() -> int32_t { handle->value->stop(); return QVN_TD_OK; }));
    }
}

qvn_td_filter* QVN_TD_CALL qvn_td_filter_create(uint16_t service)
{
    return create<qvn_td_filter>([&] { return new qvn_td_filter{adapters::TsduckServiceFilter(domain::ServiceId(service)), {}}; });
}

void QVN_TD_CALL qvn_td_filter_destroy(qvn_td_filter* handle) { delete handle; }

int32_t QVN_TD_CALL qvn_td_filter_read(qvn_td_filter* handle, const uint8_t* data, uint64_t size, void* context, qvn_td_packets_cb callback)
{
    return call(handle, [&]() -> int32_t {
        if (!callback) { throw std::invalid_argument("callback"); }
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
        }), {}};
    });
}

int32_t QVN_TD_CALL qvn_td_event_reader_read(qvn_td_event_reader* handle, const uint8_t* data, uint64_t size)
{
    return call(handle, [&]() -> int32_t {
        handle->value.read(packet_span(data, size));
        return QVN_TD_OK;
    });
}

void QVN_TD_CALL qvn_td_event_reader_destroy(qvn_td_event_reader* handle) { delete handle; }

int32_t QVN_TD_CALL qvn_td_services_read(const uint8_t* data, uint64_t size, void* context, qvn_td_services_cb callback)
{
    return call([&]() -> int32_t {
        if (!callback) { throw std::invalid_argument("callback"); }
        return services(adapters::TsFileTuner::services(packet_span(data, size)), context, callback);
    });
}
