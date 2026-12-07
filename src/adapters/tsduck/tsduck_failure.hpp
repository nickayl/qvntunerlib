#pragma once

#include <array>
#include <string_view>

#include "application/tuner.hpp"

namespace qvn::adapters {

/// @brief Maps the cause named by TSDuck to the application failure.
[[nodiscard]] inline application::TunerError tuner_error_from_report(std::string_view report)
{
    using application::TunerError;
    struct Known { std::string_view fragment; TunerError error; };
    constexpr std::array known{
        Known{"cannot start DirectShow graph", TunerError::busy},
        Known{"Device or resource busy", TunerError::busy},
        Known{"no input DVB signal", TunerError::no_signal},
        Known{"PhysicalLayerPipeId", TunerError::plp_unsupported},
        Known{"physical layer pipe", TunerError::plp_unsupported},
        Known{"no such device", TunerError::gone},
        Known{"No such device", TunerError::gone},
        Known{"not found", TunerError::gone},
    };
    for (const auto& each : known) {
        if (report.find(each.fragment) != std::string_view::npos) { return each.error; }
    }
    return TunerError::failed;
}

} // namespace qvn::adapters
