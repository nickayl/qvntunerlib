#pragma once

#include <compare>
#include <cstdint>
#include <expected>

#include "domain/value_error.hpp"

namespace qvn::domain {

/// @brief Represents the carrier frequency of a multiplex, in hertz.
class Frequency final {
public:
    /// @brief The lowest frequency a broadcast tuner is asked for.
    static constexpr std::uint64_t lowest_hertz = 42'000'000;

    /// @brief The highest frequency a broadcast tuner is asked for: the top of the satellite downlink band.
    static constexpr std::uint64_t highest_hertz = 12'750'000'000;

    /// @brief Makes a frequency from a count of hertz.
    /// @param hertz The frequency in hertz.
    /// @return The frequency, or the refusal when it lies outside the broadcast bands.
    [[nodiscard]] static std::expected<Frequency, ValueError> from_hertz(std::uint64_t hertz) noexcept;

    /// @brief Gets the frequency in hertz.
    /// @return The count of hertz.
    [[nodiscard]] constexpr std::uint64_t hertz() const noexcept { return hertz_; }

    /// @brief Orders two frequencies by their hertz.
    [[nodiscard]] friend constexpr auto operator<=>(Frequency, Frequency) noexcept = default;

private:
    constexpr explicit Frequency(std::uint64_t hertz) noexcept : hertz_(hertz) {}

    std::uint64_t hertz_;
};

} // namespace qvn::domain