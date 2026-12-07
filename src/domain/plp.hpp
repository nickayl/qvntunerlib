#pragma once

#include <compare>
#include <cstdint>
#include <expected>

#include "domain/value_error.hpp"

namespace qvn::domain {

/// @brief Identifies a physical layer pipe of a DVB-T2 multiplex.
class Plp final {
public:
    /// @brief The highest identifier the standard admits.
    static constexpr int highest = 255;

    /// @brief Makes a pipe identifier from a number read outside the process.
    /// @param identifier The identifier, from 0 to 255.
    /// @return The identifier, or the refusal when it lies outside that range.
    [[nodiscard]] static std::expected<Plp, ValueError> from(int identifier) noexcept;

    /// @brief Gets the identifier.
    /// @return A number from 0 to 255.
    [[nodiscard]] constexpr std::uint8_t value() const noexcept { return value_; }

    /// @brief Orders two identifiers by their number.
    [[nodiscard]] friend constexpr auto operator<=>(Plp, Plp) noexcept = default;

private:
    constexpr explicit Plp(std::uint8_t value) noexcept : value_(value) {}

    std::uint8_t value_;
};

} // namespace qvn::domain