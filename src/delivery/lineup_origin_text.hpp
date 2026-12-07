#pragma once

#include <string_view>
#include <utility>

#include "application/lineup_source.hpp"

namespace qvn::delivery {

/// @brief Writes the origin from the line-up role in the native interface.
/// @param origin The origin reported by the application.
/// @return Its stable wire name.
[[nodiscard]] constexpr std::string_view code_of(application::LineupOrigin origin) noexcept
{
    switch (origin) {
    case application::LineupOrigin::empty: return "empty";
    case application::LineupOrigin::restored: return "restored";
    case application::LineupOrigin::scanned: return "scanned";
    }
    std::unreachable();
}

} // namespace qvn::delivery
