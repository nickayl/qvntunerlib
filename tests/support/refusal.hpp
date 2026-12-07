#pragma once

#include <expected>
#include <optional>

// Reads the refusal of an answer without touching the error of an answer that holds a value.
template <typename Value, typename Error>
[[nodiscard]] std::optional<Error> refusal_of(const std::expected<Value, Error>& answer)
{
    return answer ? std::nullopt : std::optional<Error>(answer.error());
}