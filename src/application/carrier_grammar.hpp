#pragma once

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "application/carrier_plan.hpp"

namespace qvn::application {

/// @brief Explains why carrier text was refused.
enum class CarrierError {
    /// @brief The delivery, field count or numeric syntax is not accepted.
    syntax,
    /// @brief A number is outside the carrier's representable range.
    range,
};

/// @brief Represents one parsed carrier, independent of its textual spelling.
class CarrierGrammar final {
public:
    /// @brief Parses t, t2, c, s, a or a legacy bare terrestrial frequency.
    /// @param text The carrier, with integral hertz, bandwidth and symbol rate.
    /// @return The carrier or the reason it was refused.
    [[nodiscard]] static std::expected<CarrierGrammar, CarrierError> parse(std::string_view text);

    /// @brief Gets the immutable multiplex described by the grammar.
    [[nodiscard]] std::shared_ptr<const domain::Multiplex> multiplex() const { return multiplex_; }

private:
    explicit CarrierGrammar(std::shared_ptr<const domain::Multiplex> multiplex) : multiplex_(std::move(multiplex)) {}
    std::shared_ptr<const domain::Multiplex> multiplex_;
};

/// @brief Holds a checked list of explicitly named carriers.
class ExplicitCarrierPlan final : public CarrierPlan {
public:
    /// @brief Parses each carrier, rejecting the entire list on the first invalid one.
    /// @param entries The carriers in their requested order.
    /// @return The checked list, deduplicated without reordering, or the refusal.
    [[nodiscard]] static std::expected<ExplicitCarrierPlan, CarrierError> parse(std::span<const std::string> entries);

    /// @inheritdoc
    [[nodiscard]] std::vector<CarrierAlternatives> groups() const override;

private:
    explicit ExplicitCarrierPlan(std::vector<std::shared_ptr<const domain::Multiplex>> carriers) : carriers_(std::move(carriers)) {}
    std::vector<std::shared_ptr<const domain::Multiplex>> carriers_;
};

} // namespace qvn::application
