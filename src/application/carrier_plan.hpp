#pragma once

#include <algorithm>
#include <iterator>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "domain/multiplex.hpp"

namespace qvn::application {

/// @brief Holds the ordered alternative ways of locking one physical carrier.
class CarrierAlternatives final {
public:
    /// @brief Initializes a group with a first candidate and any fallback candidates.
    /// @exception std::invalid_argument Any candidate is null.
    explicit CarrierAlternatives(std::shared_ptr<const domain::Multiplex> first,
        std::vector<std::shared_ptr<const domain::Multiplex>> rest = {})
        : candidates_{std::move(first)}
    {
        candidates_.insert(candidates_.end(), std::make_move_iterator(rest.begin()), std::make_move_iterator(rest.end()));
        if (std::ranges::any_of(candidates_, [](const auto& each) { return !each; })) {
            throw std::invalid_argument("Carrier candidate is null");
        }
    }

    /// @brief Gets the candidates, in the order of tuning preference.
    [[nodiscard]] std::span<const std::shared_ptr<const domain::Multiplex>> candidates() const noexcept { return candidates_; }

private:
    std::vector<std::shared_ptr<const domain::Multiplex>> candidates_;
};

/// @brief Names the carrier alternatives a scan asks.
class CarrierPlan {
public:
    virtual ~CarrierPlan() = default;

    /// @brief Gets nonempty carrier groups in the order to ask them.
    [[nodiscard]] virtual std::vector<CarrierAlternatives> groups() const = 0;

    /// @brief Gets every candidate, in group and preference order.
    [[nodiscard]] std::vector<std::shared_ptr<const domain::Multiplex>> carriers() const
    {
        std::vector<std::shared_ptr<const domain::Multiplex>> result;
        for (const auto& group : groups()) {
            const auto candidates = group.candidates();
            result.insert(result.end(), candidates.begin(), candidates.end());
        }
        return result;
    }

protected:
    CarrierPlan() = default;
    CarrierPlan(const CarrierPlan&) = default;
    CarrierPlan& operator=(const CarrierPlan&) = default;
};

} // namespace qvn::application
