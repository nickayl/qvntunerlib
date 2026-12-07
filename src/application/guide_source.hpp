#pragma once

#include <string>

namespace qvn::application {

/// @brief Supplies the guide of the channels a device serves.
class GuideSource {
public:
    virtual ~GuideSource() = default;

    /// @brief Writes the guide as it stands.
    /// @return An XMLTV document in UTF-8.
    [[nodiscard]] virtual std::string document() const = 0;
};

} // namespace qvn::application