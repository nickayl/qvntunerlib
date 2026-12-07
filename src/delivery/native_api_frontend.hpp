#pragma once

#include <memory>
#include <string>

#include "application/guide_source.hpp"
#include "application/lineup_source.hpp"
#include "application/scan_control.hpp"
#include "delivery/delivery_frontend.hpp"

namespace qvn::delivery {

/// @brief Serves the interface of the device that is its own: health, line-up, guide and scans.
class NativeApiFrontend final : public DeliveryFrontend {
public:
    /// @brief The version of the interface, which every path carries.
    static constexpr int version = 1;

    /// @brief Initializes the frontend.
    /// @param guide The guide served; it outlives this object.
    /// @param lineup The line-up served; it outlives this object.
    /// @param scans The scans started and described; it outlives this object.
    /// @param token The secret a request that changes state carries; when empty such requests are refused.
    /// @param logger The logger requests are written to.
    NativeApiFrontend(const application::GuideSource& guide, const application::LineupSource& lineup, application::ScanControl& scans,
        std::string token, std::shared_ptr<spdlog::logger> logger);

    ~NativeApiFrontend() override;

protected:
    [[nodiscard]] std::string_view name() const override { return "native API"; }

    void mount(httplib::Server& server) override;

private:
    [[nodiscard]] bool carries_token(const httplib::Request& request) const;

    const application::GuideSource& guide_;
    const application::LineupSource& lineup_;
    application::ScanControl& scans_;
    std::string token_;
};

} // namespace qvn::delivery