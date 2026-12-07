#pragma once

#include <vector>

#include "application/channel_numbering.hpp"

namespace qvn::application {

/// @brief Describes whether and how the current line-up became available.
enum class LineupOrigin {
    /// @brief No channels are available.
    empty,
    /// @brief Channels were restored from a previous successful scan.
    restored,
    /// @brief Channels came from a successful scan of this process.
    scanned,
};

/// @brief Defines where a frontend reads the line-up it serves.
class LineupSource {
public:
    virtual ~LineupSource() = default;

    /// @brief Gets the line-up as it stands now.
    /// @return The numbered services, ordered by their number; empty before the first scan.
    [[nodiscard]] virtual std::vector<NumberedService> services() const = 0;

    /// @brief Gets the origin of the current line-up.
    /// @return Empty, restored or scanned.
    [[nodiscard]] virtual LineupOrigin origin() const = 0;

protected:
    LineupSource() = default;
    LineupSource(const LineupSource&) = default;
    LineupSource& operator=(const LineupSource&) = default;
};

} // namespace qvn::application
