#pragma once

#include <compare>
#include <cstdint>
#include <expected>

#include "domain/value_error.hpp"

namespace qvn::domain {

/// @brief Represents the logical channel number a network gives a service.
class Lcn final {
public:
    /// @brief The highest number the descriptor's ten bits carry.
    static constexpr int highest = 1023;

    /// @brief Makes a channel number from a number read from a table.
    /// @param number The number, from 1 to 1023; zero means the network gave none.
    /// @return The channel number, or the refusal when it lies outside that range.
    [[nodiscard]] static constexpr std::expected<Lcn, ValueError> from(int number) noexcept
    {
        if (number < 1) {
            return std::unexpected(ValueError::below_range);
        }
        if (number > highest) {
            return std::unexpected(ValueError::above_range);
        }
        return Lcn(static_cast<std::uint16_t>(number));
    }

    /// @brief Gets the number.
    /// @return A number from 1 to 1023.
    [[nodiscard]] constexpr std::uint16_t value() const noexcept { return value_; }

    /// @brief Orders two channel numbers as a viewer counts them.
    [[nodiscard]] friend constexpr auto operator<=>(Lcn, Lcn) noexcept = default;

private:
    constexpr explicit Lcn(std::uint16_t value) noexcept : value_(value) {}

    std::uint16_t value_;
};

} // namespace qvn::domain