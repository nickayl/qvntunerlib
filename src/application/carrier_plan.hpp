#pragma once

#include <memory>
#include <vector>

#include "domain/multiplex.hpp"

namespace qvn::application {

/// @brief Names the carriers a scan asks.
class CarrierPlan {
public:
    virtual ~CarrierPlan() = default;

    /// @brief Gets the carriers, each once, in the order to ask them.
    /// @return The carriers.
    [[nodiscard]] virtual std::vector<std::shared_ptr<const domain::Multiplex>> carriers() const = 0;

protected:
    CarrierPlan() = default;
    CarrierPlan(const CarrierPlan&) = default;
    CarrierPlan& operator=(const CarrierPlan&) = default;
};

} // namespace qvn::application