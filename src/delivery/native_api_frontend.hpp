#pragma once

#include <memory>

#include "application/guide_source.hpp"
#include "delivery/delivery_frontend.hpp"

namespace qvn::delivery {

/// @brief Serves the interface of the device that is its own: the guide and its health.
class NativeApiFrontend final : public DeliveryFrontend {
public:
    /// @brief The version of the interface, which every path carries.
    static constexpr int version = 1;

    /// @brief Initializes the frontend.
    /// @param guide The guide served; it outlives this object.
    /// @param logger The logger requests are written to.
    NativeApiFrontend(const application::GuideSource& guide, std::shared_ptr<spdlog::logger> logger);

    ~NativeApiFrontend() override;

protected:
    [[nodiscard]] std::string_view name() const override { return "native API"; }

    void mount(httplib::Server& server) override;

private:
    const application::GuideSource& guide_;
};

} // namespace qvn::delivery