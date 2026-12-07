#pragma once

#include "application/tuner.hpp"

namespace qvn::application {

/// @brief Receives the outcome of a reception stream.
class StreamDiagnostic {
public:
    virtual ~StreamDiagnostic() = default;
    /// @brief Reports a normal stream end.
    virtual void ended() noexcept = 0;
    /// @brief Reports an unexpected stream failure.
    /// @param reason The tuner failure.
    virtual void failed(TunerError reason) noexcept = 0;
protected:
    StreamDiagnostic() = default;
};

} // namespace qvn::application
