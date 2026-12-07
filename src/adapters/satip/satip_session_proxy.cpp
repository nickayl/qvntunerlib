#include "adapters/satip/satip_session.hpp"

#include "adapters/native_carrier_wire.hpp"
#include "adapters/native_handle.hpp"
#include "adapters/native_signal_wire.hpp"
#include "adapters/satip/satip_bridge.hpp"
#include "adapters/satip/satip_packet_batch.hpp"
#include "adapters/satip/satip_status.hpp"

#include <spdlog/spdlog.h>

namespace qvn::adapters {
using application::TunerError;

class SatIpSession::Connection final {
public:
    Connection(const std::string& source, std::size_t index, std::chrono::milliseconds wait, spdlog::logger& logger)
        : handle_(bridge_, bridge_.client_create({source.data(), source.size()}, index, static_cast<std::uint64_t>(wait.count()))), logger_(logger) {}
    ~Connection() { bridge_.client_stop(handle_.get()); }

    [[nodiscard]] bool present() const
    {
        if (handle_ && bridge_.client_present(handle_.get()) == QVN_SI_OK) { return true; }
        SPDLOG_LOGGER_DEBUG(&logger_, "SAT>IP probe refused: {}.", bridge_.diagnostic(handle_.get(), nullptr));
        return false;
    }

    [[nodiscard]] std::expected<void, TunerError> start(const domain::Multiplex& multiplex)
    {
        if (!handle_) {
            SPDLOG_LOGGER_WARN(&logger_, "SAT>IP client creation refused: {}.", bridge_.diagnostic(nullptr, nullptr));
            return std::unexpected(TunerError::failed);
        }
        CarrierWireWriter writer;
        const auto carrier = multiplex.accept(writer);
        const auto status = bridge_.client_start(handle_.get(), &carrier);
        if (status != QVN_SI_OK) {
            SPDLOG_LOGGER_WARN(&logger_, "SAT>IP tuning refused: {}.", bridge_.diagnostic(handle_.get(), nullptr));
            return std::unexpected(SatIpStatus().tuner(status, &logger_));
        }
        return {};
    }

    [[nodiscard]] std::span<const std::uint8_t> packets()
    {
        bytes_.clear();
        if (handle_) {
            SatIpPacketBatch batch;
            const auto status = bridge_.client_packets(handle_.get(), SatIpPacketBatch::receive, &batch);
            if (status == QVN_SI_OK && batch.valid()) {
                bytes_ = std::move(batch.bytes);
            } else if (status != QVN_SI_IDLE) {
                static_cast<void>(SatIpStatus().tuner(status, &logger_));
                SPDLOG_LOGGER_WARN(&logger_, "SAT>IP packet read refused: {}.", status == QVN_SI_OK ? "bridge.invalid_batch" : bridge_.diagnostic(handle_.get(), nullptr));
            }
        }
        return bytes_;
    }

    [[nodiscard]] std::expected<application::SignalReading, TunerError> signal()
    {
        if (!handle_) { return std::unexpected(TunerError::gone); }
        qvn_native_signal reading{};
        const auto status = bridge_.client_signal(handle_.get(), &reading);
        if (status != QVN_SI_OK) {
            SPDLOG_LOGGER_DEBUG(&logger_, "SAT>IP signal unavailable: {}.", bridge_.diagnostic(handle_.get(), nullptr));
            return std::unexpected(SatIpStatus().tuner(status, &logger_));
        }
        return SignalWire().read(reading);
    }

private:
    SatIpBridge bridge_;
    NativeHandle<qvn_si_client, &SatIpBridge::client_destroy> handle_;
    std::vector<std::uint8_t> bytes_;
    spdlog::logger& logger_;
};

SatIpSession::SatIpSession(std::string source, std::size_t index, std::chrono::milliseconds wait)
    : SatIpSession(std::move(source), index, wait, spdlog::default_logger()) {}

SatIpSession::SatIpSession(std::string source, std::size_t index, std::chrono::milliseconds wait, std::shared_ptr<spdlog::logger> logger)
    : source_(std::move(source)), index_(index), wait_(wait), logger_(std::move(logger)) {}

SatIpSession::~SatIpSession() { stop(); }

std::expected<void, TunerError> SatIpSession::start(const domain::Multiplex& multiplex)
{
    stop();
    try {
        auto connection = std::make_unique<Connection>(source_, index_, wait_, *logger_);
        const auto result = connection->start(multiplex);
        if (!result) {
            return result;
        }
        connection_ = std::move(connection);
        return {};
    } catch (const std::exception& error) {
        SPDLOG_LOGGER_WARN(logger_, "SAT>IP bridge could not be opened: {}.", error.what());
        return std::unexpected(TunerError::failed);
    }
}

void SatIpSession::stop() noexcept { connection_.reset(); }
std::span<const std::uint8_t> SatIpSession::packets() { return connection_ ? connection_->packets() : std::span<const std::uint8_t>{}; }

std::expected<application::SignalReading, TunerError> SatIpSession::signal()
{
    return connection_ ? connection_->signal() : std::expected<application::SignalReading, TunerError>(std::unexpected(TunerError::gone));
}

bool SatIpSession::present() const
{
    try {
        const Connection connection(source_, index_, wait_, *logger_);
        return connection.present();
    } catch (const std::exception& error) {
        SPDLOG_LOGGER_WARN(logger_, "SAT>IP bridge could not be probed: {}.", error.what());
        return false;
    }
}

} // namespace qvn::adapters
