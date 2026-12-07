#pragma once

#include <string_view>

namespace qvn::domain {

/// @brief Names why a value was refused when it was made.
enum class ValueError {
    /// @brief The value lies below the range its type admits.
    below_range,
    /// @brief The value lies above the range its type admits.
    above_range,
};

/// @brief Gets the stable code of a refusal, as logs and the API carry it.
/// @param error The refusal.
/// @return A lowercase, dot-separated code.
[[nodiscard]] constexpr std::string_view code_of(ValueError error) noexcept
{
    switch (error) {
    case ValueError::below_range:
        return "value.below_range";
    case ValueError::above_range:
        return "value.above_range";
    }
    return "value.unknown";
}

} // namespace qvn::domain