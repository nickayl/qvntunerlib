#include "delivery/satip_frontend.hpp"

#include "adapters/native_carrier_wire.hpp"
#include "adapters/native_handle.hpp"
#include "adapters/native_signal_wire.hpp"
#include "adapters/satip/satip_bridge.hpp"
#include "adapters/satip/satip_packet_batch.hpp"
#include "adapters/satip/satip_status.hpp"

#include <spdlog/spdlog.h>

namespace qvn::delivery {
using adapters::SatIpBridge;
using adapters::NativeHandle;
using adapters::SatIpPacketBatch;
using adapters::SatIpStatus;
using adapters::NativeDiagnosticText;
using adapters::SignalWire;
using adapters::carrier_from_wire;
using namespace std::chrono_literals;

class SatIpFrontend::Runtime final {
public:
    Runtime(application::MultiplexStreams& streams, const application::SignalReadings& signal, spdlog::logger& logger)
        : streams_(streams), signal_(signal), logger_(logger),
          server_(bridge_, bridge_.server_create({this, open, read, close, Runtime::signal, notice}, signal_.tuners())) {}
    ~Runtime()
    {
        if (server_) {
            bridge_.server_stop(server_.get());
        }
    }

    [[nodiscard]] std::optional<std::uint16_t> start(const std::string& host, std::uint16_t port)
    {
        std::uint16_t bound = 0;
        if (!server_ || bridge_.server_start(server_.get(), {host.data(), host.size()}, port, &bound) != QVN_SI_OK || bound == 0) {
            SPDLOG_LOGGER_WARN(&logger_, "SAT>IP bridge bind refused: {}.", bridge_.diagnostic(nullptr, server_.get()));
            return std::nullopt;
        }
        return bound;
    }

private:
    static std::int32_t QVN_SI_CALL open(void* value, const qvn_native_carrier* carrier, void** handle, std::uint64_t* tuner) noexcept
    {
        if (!value || !carrier || !handle || !tuner) { return QVN_SI_FAILED; }
        *handle = nullptr;
        try {
            auto& self = *static_cast<Runtime*>(value);
            const auto tuning = carrier_from_wire(*carrier);
            std::expected<application::MultiplexView, application::ChannelOpenError> view = std::unexpected(application::ChannelOpenError::failed);
            try { view = self.streams_.open_multiplex(*tuning); }
            catch (...) { return QVN_SI_INTERNAL_FAILURE; }
            if (!view) {
                SPDLOG_LOGGER_DEBUG(&self.logger_, "SAT>IP viewer refused: {}.", application::code_of(view.error()));
                return SatIpStatus().write(view.error());
            }
            if (!view->stream || view->tuner >= self.signal_.tuners()) { return QVN_SI_FAILED; }
            *tuner = view->tuner;
            *handle = view->stream.release();
            return QVN_SI_OK;
        } catch (const std::invalid_argument& error) {
            report_failure(value, QVN_SI_INVALID_REQUEST, error.what());
            return QVN_SI_INVALID_REQUEST;
        } catch (const std::exception& error) {
            report_failure(value, QVN_SI_FAILED, error.what());
            return QVN_SI_FAILED;
        } catch (...) {
            report_failure(value, QVN_SI_FAILED, "bridge.unknown_failure");
            return QVN_SI_FAILED;
        }
    }

    static std::int32_t QVN_SI_CALL read(void* value, void* handle, qvn_si_packets_cb output, void* context) noexcept
    {
        if (!value || !handle || !output) { return QVN_SI_FAILED; }
        try {
            const auto bytes = static_cast<application::ChannelStream*>(handle)->read(0ms);
            if (!bytes) { return SatIpStatus().write(bytes.error()); }
            if (bytes->empty() || bytes->size() % 188 != 0 || bytes->size() > SatIpPacketBatch::maximum) { return QVN_SI_FAILED; }
            output(context, bytes->data(), bytes->size());
            return QVN_SI_OK;
        } catch (const std::invalid_argument& error) {
            report_failure(value, QVN_SI_INVALID_REQUEST, error.what());
            return QVN_SI_INVALID_REQUEST;
        } catch (const std::exception& error) {
            report_failure(value, QVN_SI_FAILED, error.what());
            return QVN_SI_FAILED;
        } catch (...) {
            report_failure(value, QVN_SI_FAILED, "bridge.unknown_failure");
            return QVN_SI_FAILED;
        }
    }

    static void QVN_SI_CALL close(void*, void* handle) noexcept { delete static_cast<application::ChannelStream*>(handle); }

    static std::int32_t QVN_SI_CALL signal(void* value, std::uint64_t tuner, qvn_native_signal* reading) noexcept
    {
        if (!value || !reading) { return QVN_SI_FAILED; }
        try {
            const auto& self = *static_cast<Runtime*>(value);
            if (tuner >= self.signal_.tuners()) { return QVN_SI_GONE; }
            const auto result = self.signal_.read(static_cast<std::size_t>(tuner));
            if (!result) { return QVN_SI_GONE; }
            *reading = SignalWire().write(*result);
            return QVN_SI_OK;
        } catch (const std::invalid_argument& error) {
            report_failure(value, QVN_SI_INVALID_REQUEST, error.what());
            return QVN_SI_INVALID_REQUEST;
        } catch (const std::exception& error) {
            report_failure(value, QVN_SI_FAILED, error.what());
            return QVN_SI_FAILED;
        } catch (...) {
            report_failure(value, QVN_SI_FAILED, "bridge.unknown_failure");
            return QVN_SI_FAILED;
        }
    }

    static void report_failure(void* value, std::int32_t status, std::string_view message) noexcept
    {
        auto& self = *static_cast<Runtime*>(value);
        static_cast<void>(SatIpStatus().tuner(status, &self.logger_));
        SPDLOG_LOGGER_WARN(&self.logger_, "SAT>IP callback refused ({}): {}.", status, NativeDiagnosticText().safe(message));
    }

    static void QVN_SI_CALL notice(void* value, std::int32_t status, qvn_native_text message) noexcept
    {
        if (value && message.data && message.size <= 256) {
            const std::string_view diagnostic(message.data, static_cast<std::size_t>(message.size));
            if (status == QVN_SI_NOTICE_INTERNAL_FAILURE) {
                auto& self = *static_cast<Runtime*>(value);
                SPDLOG_LOGGER_ERROR(&self.logger_, "SAT>IP bridge internal failure: {}.", NativeDiagnosticText().safe(diagnostic));
                return;
            }
            report_failure(value, status, diagnostic);
        }
    }

    SatIpBridge bridge_;
    application::MultiplexStreams& streams_;
    const application::SignalReadings& signal_;
    spdlog::logger& logger_;
    NativeHandle<qvn_si_server, &SatIpBridge::server_destroy> server_;
};

SatIpFrontend::SatIpFrontend(application::MultiplexStreams& streams, const application::SignalReadings& signal, std::shared_ptr<spdlog::logger> logger, SatIpFrontendOptions options)
    : DeliveryFrontend(std::move(logger)), streams_(streams), signal_(signal), options_(options) {}

SatIpFrontend::~SatIpFrontend() { stop(); }

std::expected<std::uint16_t, FrontendError> SatIpFrontend::bind(const std::string& host, std::uint16_t port)
{
    if (options_.reclamation != SatIpFrontendOptions::default_reclamation) {
        return std::unexpected(FrontendError::bind_failed);
    }
    try {
        auto runtime = std::make_unique<Runtime>(streams_, signal_, log());
        const auto bound = runtime->start(host, port);
        if (!bound) { return std::unexpected(FrontendError::bind_failed); }
        runtime_ = std::move(runtime);
        return *bound;
    } catch (const std::exception& error) {
        SPDLOG_LOGGER_WARN(&log(), "SAT>IP bridge could not be opened: {}.", error.what());
        return std::unexpected(FrontendError::bind_failed);
    }
}

void SatIpFrontend::shutdown() { runtime_.reset(); }

} // namespace qvn::delivery
