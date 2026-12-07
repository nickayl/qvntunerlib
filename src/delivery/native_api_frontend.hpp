#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "application/device_inventory.hpp"
#include "application/guide_source.hpp"
#include "application/lineup_source.hpp"
#include "application/scan_control.hpp"
#include "application/recording_leases.hpp"
#include "application/signal_board.hpp"
#include "delivery/delivery_frontend.hpp"

namespace qvn::delivery {

/// @brief Serves the interface of the device that is its own: health, devices, line-up, guide, scans and signal.
class NativeApiFrontend final : public HttpDeliveryFrontend {
public:
    /// @brief The version of the interface, which every path carries.
    static constexpr int version = 1;
    /// @brief The independently versioned native product.
    static constexpr std::string_view product_version = QVN_VERSION;
    /// @brief Default interval of signal events.
    static constexpr std::chrono::seconds default_signal_pace{1};
    /// @brief Reads the host's cumulative logger failures.
    using LogFailures = std::function<std::uint64_t()>;

    /// @brief Initializes the frontend.
    /// @param guide The guide served; it outlives this object.
    /// @param lineup The line-up served; it outlives this object.
    /// @param scans The scans started and described; it outlives this object.
    /// @param recordings The recording lease role; it outlives this object.
    /// @param token The secret a request that changes state carries; when empty such requests are refused.
    /// @param signal The readings of the tuners; it outlives this object.
    /// @param devices The tuners of the machine; it outlives this object.
    /// @param logger The logger requests are written to.
    /// @param signal_pace The time between two events of the signal stream.
    /// @param log_failures The optional reader of the host's logger failure count.
    NativeApiFrontend(const application::GuideSource& guide, const application::LineupSource& lineup, application::ScanControl& scans, application::RecordingLeases& recordings,
        std::string token, const application::SignalReadings& signal, const application::DeviceInventory& devices,
        std::shared_ptr<spdlog::logger> logger,
        std::chrono::milliseconds signal_pace = default_signal_pace, LogFailures log_failures = {});

    ~NativeApiFrontend() override;

protected:
    /// @inheritdoc
    [[nodiscard]] std::string_view name() const override { return "native API"; }

    /// @inheritdoc
    void mount(httplib::Server& server) override;

    /// @inheritdoc
    [[nodiscard]] std::string_view log_route(const httplib::Request& request) const override;

private:
    [[nodiscard]] bool permits_recordings(const httplib::Request& request, httplib::Response& response) const;
    [[nodiscard]] bool permits_scan(const httplib::Request& request, httplib::Response& response) const;
    [[nodiscard]] bool carries_token(const httplib::Request& request) const;
    [[nodiscard]] std::string signal_document() const;

    const application::GuideSource& guide_;
    const application::LineupSource& lineup_;
    application::ScanControl& scans_;
    application::RecordingLeases& recordings_;
    std::string token_;
    const application::SignalReadings& signal_;
    const application::DeviceInventory& devices_;
    std::chrono::milliseconds signal_pace_;
    LogFailures log_failures_;
};

} // namespace qvn::delivery
