#pragma once

#include <vector>

#include "application/channel_numbering.hpp"

namespace qvn::application {

/// @brief Defines where a frontend reads the line-up it serves.
class LineupSource {
public:
    virtual ~LineupSource() = default;

    /// @brief Gets the line-up as it stands now.
    /// @return The numbered services, ordered by their number; empty before the first scan.
    [[nodiscard]] virtual std::vector<NumberedService> services() const = 0;

protected:
    LineupSource() = default;
    LineupSource(const LineupSource&) = default;
    LineupSource& operator=(const LineupSource&) = default;
};

} // namespace qvn::application