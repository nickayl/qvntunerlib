#pragma once

#include <expected>
#include <optional>

/// @brief Reads an expected result's refusal.
/// @tparam Value The successful value type.
/// @tparam Error The refusal type.
/// @param answer The result.
/// @return The refusal, or none on success.
template <typename Value, typename Error>
[[nodiscard]] std::optional<Error> refusal_of(const std::expected<Value, Error>& answer)
{
    return answer ? std::nullopt : std::optional<Error>(answer.error());
}
