#pragma once

#include <string>
#include <string_view>

namespace qvn::delivery {

/// @brief Writes text as a JSON string.
class JsonText final {
public:
    /// @brief Quotes text.
    /// @param text The text, in UTF-8.
    /// @return The text between quotes, with quotes, backslashes and control characters escaped.
    [[nodiscard]] std::string quoted(std::string_view text) const;
};

} // namespace qvn::delivery