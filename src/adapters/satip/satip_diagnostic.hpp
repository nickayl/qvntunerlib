#pragma once

#include <algorithm>
#include <array>
#include <string_view>
#include <exception>
#include <stdexcept>
#include <cstdint>
#include <cstddef>
#include <mutex>

#include "adapters/satip/satip_c.h"
#include "adapters/bounded_diagnostic.hpp"

namespace qvn::adapters {

/// @brief Bounded per-handle diagnostics that never allocate across a C ABI.
class SatIpLastError final {
public:
    /// @brief Clears the diagnostic before an operation.
    void clear() noexcept { diagnostic_.clear(); }

    /// @brief Stores bounded text and returns the named status.
    std::int32_t fail(std::int32_t status, std::string_view text) noexcept
    {
        diagnostic_.set(text);
        return status;
    }

    /// @brief Invokes an operation without letting an exception cross the ABI.
    template<typename Function>
    std::int32_t call(Function&& function) noexcept
    {
        clear();
        try { return function(); }
        catch (const std::invalid_argument& error) { return fail(QVN_SI_INVALID_REQUEST, error.what()); }
        catch (const std::exception& error) { return fail(QVN_SI_FAILED, error.what()); }
        catch (...) { return fail(QVN_SI_FAILED, "bridge.unknown_failure"); }
    }

    /// @brief Copies at most the bounded diagnostic into caller-owned memory.
    std::uint64_t copy(char* destination, std::uint64_t capacity) const noexcept
    {
        return diagnostic_.copy(destination, capacity);
    }

private:
    BoundedDiagnostic<256> diagnostic_;
};

} // namespace qvn::adapters
