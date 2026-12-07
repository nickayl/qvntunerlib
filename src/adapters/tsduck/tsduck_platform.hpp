#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

#include "application/vendor_extension.hpp"

namespace ts { class Tuner; class Report; }

namespace qvn::adapters {

class BdaVendorExtensions;

/// @brief USB identifiers reported by a platform device reader.
struct TsduckDeviceIdentity {
    /// @brief The USB vendor.
    std::uint16_t vendor;
    /// @brief The USB product.
    std::uint16_t product;
};

/// @brief Retains thread-local platform initialization for the lifetime of a tuner.
class TsduckThreadContext {
public:
    virtual ~TsduckThreadContext() = default;
protected:
    TsduckThreadContext() = default;
};

/// @brief Platform role of a native TSDuck receiver.
class TsduckPlatform {
public:
    virtual ~TsduckPlatform() = default;
    TsduckPlatform(const TsduckPlatform&) = delete;
    TsduckPlatform& operator=(const TsduckPlatform&) = delete;

#if defined(_WIN32)
    /// @brief Creates a Windows platform bound to its owning vendor registry.
    [[nodiscard]] static std::unique_ptr<TsduckPlatform> create(BdaVendorExtensions& registry);
#else
    /// @brief Creates the platform of the current native build.
    [[nodiscard]] static std::unique_ptr<TsduckPlatform> create();
#endif

    /// @brief Identifies a USB model through the supported platform source.
    [[nodiscard]] virtual std::optional<TsduckDeviceIdentity> identify(std::string_view path) const = 0;

    /// @brief Initializes the calling thread; null means no setup is needed.
    [[nodiscard]] virtual std::unique_ptr<TsduckThreadContext> enter_thread(ts::Report& report) const = 0;

    /// @brief Whether a pipe selection needs independent NIT confirmation.
    [[nodiscard]] virtual bool requires_pipe_confirmation() const noexcept = 0;

    /// @brief Whether this SDK can report a separate signal quality measure.
    [[nodiscard]] virtual bool supports_quality() const noexcept = 0;

    /// @brief Makes the signal role of the currently open tuner.
    [[nodiscard]] virtual std::unique_ptr<application::VendorExtension> signal_extension(ts::Tuner& tuner) const = 0;

protected:
    TsduckPlatform() = default;
};

} // namespace qvn::adapters
