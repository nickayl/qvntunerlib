#pragma once

#include <optional>

#include "application/signal_board.hpp"
#include "domain/plp.hpp"

namespace qvn::application {

/// @brief Reaches what one maker's tuner offers beyond the common driver: true measures and pipe selection.
class VendorExtension {
public:
    virtual ~VendorExtension() = default;
    VendorExtension(const VendorExtension&) = delete;
    VendorExtension& operator=(const VendorExtension&) = delete;

    /// @brief Reads the signal as the maker's own interface states it.
    /// @return The reading in real units, or nothing when the tuner does not answer.
    [[nodiscard]] virtual std::optional<SignalReading> measure() = 0;

    /// @brief Selects the pipe of a second-generation multiplex.
    /// @param pipe The pipe.
    /// @return `true` if the tuner took the selection; otherwise, `false`.
    [[nodiscard]] virtual bool select(domain::Plp pipe) = 0;

protected:
    VendorExtension() = default;
};

} // namespace qvn::application