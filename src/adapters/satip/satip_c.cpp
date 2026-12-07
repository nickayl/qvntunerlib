#include "adapters/satip/satip_c.h"

#include "adapters/native_carrier_wire.hpp"
#include "adapters/native_signal_wire.hpp"
#include "adapters/satip/satip_packet_batch.hpp"
#include "adapters/satip/satip_diagnostic.hpp"
#include "adapters/satip/satip_session.hpp"
#include "adapters/satip/satip_status.hpp"
#include "delivery/satip_frontend.hpp"

#include <spdlog/sinks/null_sink.h>
#include <spdlog/sinks/base_sink.h>

namespace {
using namespace qvn;
using namespace qvn::adapters;

[[nodiscard]] std::shared_ptr<spdlog::logger> quiet_log()
{
    return std::make_shared<spdlog::logger>("SAT>IP bridge", std::make_shared<spdlog::sinks::null_sink_mt>());
}

[[nodiscard]] std::optional<std::string> text(qvn_native_text value, std::uint64_t maximum)
{
    if (!value.data || value.size == 0 || value.size > maximum) {
        return std::nullopt;
    }
    std::string result(value.data, static_cast<std::size_t>(value.size));
    return result.find('\0') == result.npos ? std::optional{std::move(result)} : std::nullopt;
}

thread_local SatIpLastError create_error;

void notice(qvn_si_callbacks callbacks, SatIpLastError& error, std::int32_t status, std::string_view message) noexcept
{
    error.fail(status, message);
    const auto count = (std::min)(message.size(), std::size_t{256});
    callbacks.notice(callbacks.context, status, {message.data(), count});
}

class CallbackErrorSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
    CallbackErrorSink(qvn_si_callbacks callbacks, SatIpLastError& error) : callbacks_(callbacks), error_(error) {}
private:
    void sink_it_(const spdlog::details::log_msg& message) override
    {
        if (message.level >= spdlog::level::err) {
            notice(callbacks_, error_, QVN_SI_NOTICE_INTERNAL_FAILURE, "bridge.internal_failure");
        }
    }
    void flush_() override {}
    qvn_si_callbacks callbacks_;
    SatIpLastError& error_;
};

std::shared_ptr<spdlog::logger> server_log(qvn_si_callbacks callbacks, SatIpLastError& error)
{
    return std::make_shared<spdlog::logger>("SAT>IP bridge", std::make_shared<CallbackErrorSink>(callbacks, error));
}

class CallbackStream final : public application::ChannelStream {
public:
    CallbackStream(qvn_si_callbacks callbacks, void* handle, SatIpLastError& error)
        : callbacks_(callbacks), handle_(handle, Close{callbacks}), error_(error) {}

    std::expected<std::vector<std::uint8_t>, application::StreamEnd> read(std::chrono::milliseconds) override
    {
        SatIpPacketBatch result;
        const auto status = callbacks_.read(callbacks_.context, handle_.get(), SatIpPacketBatch::receive, &result);
        if (status != QVN_SI_OK) {
            return std::unexpected(SatIpStatus().stream(status));
        }
        if (!result.valid()) {
            notice(callbacks_, error_, QVN_SI_FAILED, "bridge.invalid_batch");
            return std::unexpected(application::StreamEnd::source_ended);
        }
        return std::move(result.bytes);
    }
private:
    struct Close {
        qvn_si_callbacks callbacks;
        void operator()(void* handle) const noexcept { callbacks.close(callbacks.context, handle); }
    };
    qvn_si_callbacks callbacks_;
    std::unique_ptr<void, Close> handle_;
    SatIpLastError& error_;
};

class CallbackStreams final : public application::MultiplexStreams {
public:
    CallbackStreams(qvn_si_callbacks callbacks, std::size_t tuners, SatIpLastError& error) : callbacks_(callbacks), tuners_(tuners), error_(error) {}
    std::expected<application::MultiplexView, application::ChannelOpenError> open_multiplex(const domain::Multiplex& multiplex) override
    {
        CarrierWireWriter writer;
        const auto carrier = multiplex.accept(writer);
        void* handle = nullptr;
        std::uint64_t tuner = 0;
        const auto status = callbacks_.open(callbacks_.context, &carrier, &handle, &tuner);
        if (status != QVN_SI_OK || !handle || tuner >= tuners_) {
            if (status == QVN_SI_INTERNAL_FAILURE) {
                notice(callbacks_, error_, QVN_SI_NOTICE_INTERNAL_FAILURE, "bridge.viewer_creation_failed");
            }
            if (handle) {
                callbacks_.close(callbacks_.context, handle);
            }
            if (status == QVN_SI_OK) { notice(callbacks_, error_, QVN_SI_FAILED, "bridge.invalid_handle"); }
            return std::unexpected(SatIpStatus().channel(status));
        }
        try {
            return application::MultiplexView{std::make_unique<CallbackStream>(callbacks_, handle, error_), static_cast<std::size_t>(tuner)};
        } catch (const std::exception& exception) {
            callbacks_.close(callbacks_.context, handle);
            notice(callbacks_, error_, QVN_SI_FAILED, exception.what());
            return std::unexpected(application::ChannelOpenError::failed);
        } catch (...) {
            callbacks_.close(callbacks_.context, handle);
            notice(callbacks_, error_, QVN_SI_FAILED, "bridge.unknown_failure");
            return std::unexpected(application::ChannelOpenError::failed);
        }
    }
private:
    qvn_si_callbacks callbacks_;
    std::size_t tuners_;
    SatIpLastError& error_;
};

class CallbackReadings final : public application::SignalReadings {
public:
    CallbackReadings(qvn_si_callbacks callbacks, std::size_t tuners) : callbacks_(callbacks), tuners_(tuners) {}
    std::size_t tuners() const noexcept override { return tuners_; }
    std::optional<application::SignalReading> read(std::size_t tuner) const override
    {
        if (tuner >= tuners_) { return std::nullopt; }
        qvn_native_signal reading{};
        if (callbacks_.signal(callbacks_.context, tuner, &reading) != QVN_SI_OK) {
            return std::nullopt;
        }
        return SignalWire().read(reading);
    }
private:
    qvn_si_callbacks callbacks_;
    std::size_t tuners_;
};

} // namespace

struct qvn_si_client {
    explicit qvn_si_client(std::string source, std::size_t index, std::chrono::milliseconds wait)
        : session(std::move(source), index, wait, quiet_log()) {}
    SatIpLastError error;
    qvn::adapters::SatIpSession session;
};

struct qvn_si_server {
    qvn_si_server(qvn_si_callbacks callbacks, std::size_t tuners)
        : streams(callbacks, tuners, error), signal(callbacks, tuners), frontend(streams, signal, server_log(callbacks, error)) {}
    SatIpLastError error;
    CallbackStreams streams;
    CallbackReadings signal;
    qvn::delivery::SatIpFrontend frontend;
};

uint32_t QVN_SI_CALL qvn_si_version(void) { return QVN_SI_ABI_VERSION; }

qvn_si_client* QVN_SI_CALL qvn_si_client_create(qvn_native_text source, uint64_t index, uint64_t wait_ms)
{
    qvn_si_client* client = nullptr;
    create_error.call([&] {
        auto address = text(source, 2048);
        if (!address || index >= SatIpSession::tuner_count || wait_ms == 0 || wait_ms > 60'000) {
            return create_error.fail(QVN_SI_INVALID_REQUEST, "bridge.invalid_request");
        }
        client = new qvn_si_client(std::move(*address), static_cast<std::size_t>(index),
            std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(wait_ms)));
        return static_cast<std::int32_t>(QVN_SI_OK);
    });
    return client;
}

void QVN_SI_CALL qvn_si_client_destroy(qvn_si_client* client) { delete client; }

int32_t QVN_SI_CALL qvn_si_client_present(qvn_si_client* client)
{
    if (!client) { return create_error.fail(QVN_SI_GONE, "bridge.invalid_handle"); }
    return client->error.call([&] {
        return client->session.present() ? static_cast<std::int32_t>(QVN_SI_OK)
            : client->error.fail(QVN_SI_GONE, "tuner.gone");
    });
}

int32_t QVN_SI_CALL qvn_si_client_start(qvn_si_client* client, const qvn_native_carrier* carrier)
{
    if (!client) { return create_error.fail(QVN_SI_FAILED, "bridge.invalid_handle"); }
    return client->error.call([&] {
        if (!carrier) { return client->error.fail(QVN_SI_INVALID_REQUEST, "bridge.invalid_request"); }
        const auto result = client->session.start(*carrier_from_wire(*carrier));
        return result ? static_cast<std::int32_t>(QVN_SI_OK)
            : client->error.fail(SatIpStatus().write(result.error()), qvn::application::code_of(result.error()));
    });
}

int32_t QVN_SI_CALL qvn_si_client_packets(qvn_si_client* client, qvn_si_packets_cb packets, void* context)
{
    if (!client) { return create_error.fail(QVN_SI_FAILED, "bridge.invalid_handle"); }
    return client->error.call([&] {
        if (!packets) { return client->error.fail(QVN_SI_INVALID_REQUEST, "bridge.invalid_request"); }
        const auto bytes = client->session.packets();
        if (bytes.empty()) { return static_cast<std::int32_t>(QVN_SI_IDLE); }
        if (bytes.size() % 188 != 0 || bytes.size() > SatIpPacketBatch::maximum) {
            return client->error.fail(QVN_SI_FAILED, "bridge.invalid_batch");
        }
        packets(context, bytes.data(), bytes.size());
        return static_cast<std::int32_t>(QVN_SI_OK);
    });
}

int32_t QVN_SI_CALL qvn_si_client_signal(qvn_si_client* client, qvn_native_signal* reading)
{
    if (!client) { return create_error.fail(QVN_SI_FAILED, "bridge.invalid_handle"); }
    return client->error.call([&] {
        if (!reading) { return client->error.fail(QVN_SI_INVALID_REQUEST, "bridge.invalid_request"); }
        const auto result = client->session.signal();
        if (!result) { return client->error.fail(SatIpStatus().write(result.error()), qvn::application::code_of(result.error())); }
        *reading = SignalWire().write(*result);
        return static_cast<std::int32_t>(QVN_SI_OK);
    });
}

void QVN_SI_CALL qvn_si_client_stop(qvn_si_client* client)
{
    if (client) {
        client->error.clear();
        client->session.stop();
    }
}

qvn_si_server* QVN_SI_CALL qvn_si_server_create(qvn_si_callbacks callbacks, uint64_t tuners)
{
    qvn_si_server* server = nullptr;
    create_error.call([&] {
        if (!callbacks.open || !callbacks.read || !callbacks.close || !callbacks.signal || !callbacks.notice ||
            tuners == 0 || tuners > 65535) {
            return create_error.fail(QVN_SI_INVALID_REQUEST, "bridge.invalid_request");
        }
        server = new qvn_si_server(callbacks, static_cast<std::size_t>(tuners));
        return static_cast<std::int32_t>(QVN_SI_OK);
    });
    return server;
}

int32_t QVN_SI_CALL qvn_si_server_start(qvn_si_server* server, qvn_native_text host, uint16_t port, uint16_t* bound)
{
    if (!server) { return create_error.fail(QVN_SI_FAILED, "bridge.invalid_handle"); }
    return server->error.call([&] {
        const auto address = text(host, 64);
        if (!address || !bound) { return server->error.fail(QVN_SI_INVALID_REQUEST, "bridge.invalid_request"); }
        const auto result = server->frontend.start(*address, port);
        if (!result) { return server->error.fail(QVN_SI_FAILED, qvn::delivery::code_of(result.error())); }
        *bound = *result;
        return static_cast<std::int32_t>(QVN_SI_OK);
    });
}

void QVN_SI_CALL qvn_si_server_stop(qvn_si_server* server)
{
    if (server) {
        server->error.call([&] {
            server->frontend.stop();
            return static_cast<std::int32_t>(QVN_SI_OK);
        });
    }
}

void QVN_SI_CALL qvn_si_server_destroy(qvn_si_server* server) { delete server; }

uint64_t QVN_SI_CALL qvn_si_last_error(qvn_si_client* client, qvn_si_server* server, char* destination, uint64_t capacity)
{
    if (client && server) { return 0; }
    if (client) { return client->error.copy(destination, capacity); }
    if (server) { return server->error.copy(destination, capacity); }
    return create_error.copy(destination, capacity);
}
