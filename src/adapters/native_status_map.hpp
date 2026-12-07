#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

namespace qvn::adapters {

/// @brief A C or C++ enumeration.
template<typename T>
concept StatusEnum = std::is_enum_v<T>;

/// @brief An enumeration that does not convert implicitly to an integer.
template<typename T>
concept ScopedStatus = std::is_scoped_enum_v<T>;

/// @brief Maps a status through a fixed table and reports unknown values.
/// @tparam Status The source enumeration.
/// @tparam Value The destination enumeration.
/// @tparam N The number of entries.
/// @tparam OnUnknown The unknown-status callback type.
/// @param table The supported statuses and their mapped values.
/// @param value The status to map.
/// @param fallback The value used for an unknown status.
/// @param on_unknown The callback invoked for an unknown status.
/// @return The mapped value, or the fallback.
template<StatusEnum Status, StatusEnum Value, std::size_t N, typename OnUnknown>
    requires (ScopedStatus<Status> || ScopedStatus<Value>) && std::invocable<OnUnknown, Status>
[[nodiscard]] constexpr Value map_status(const std::array<std::pair<Status, Value>, N>& table, Status value,
    Value fallback, OnUnknown&& on_unknown)
{
    for (const auto& [key, mapped] : table) {
        if (key == value) { return mapped; }
    }
    std::invoke(std::forward<OnUnknown>(on_unknown), value);
    return fallback;
}

} // namespace qvn::adapters
