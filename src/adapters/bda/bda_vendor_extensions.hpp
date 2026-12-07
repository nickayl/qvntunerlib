#pragma once

#include <compare>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "application/vendor_extension.hpp"

namespace qvn::adapters {

/// @brief Names a malformed model identifier.
enum class BdaIdentityError { malformed };

/// @brief Identifies a USB model independently of its device instance.
struct BdaDeviceId {
    /// @brief USB vendor.
    std::uint16_t vendor;
    /// @brief USB product.
    std::uint16_t product;
    /// @brief Reads the exact USB model from a BDA device path, if present.
    [[nodiscard]] static std::expected<std::optional<BdaDeviceId>, BdaIdentityError> read(std::string_view path);
    [[nodiscard]] friend auto operator<=>(const BdaDeviceId&, const BdaDeviceId&) = default;
};

/// @brief Describes the capability of a vendor registry entry.
enum class BdaNotice {
    /// @brief The registered device has no supported calibrated property interface.
    uncalibrated_measure,
    /// @brief The model is not in the registry.
    unknown_device,
    /// @brief A device path contained an invalid USB model identifier.
    malformed_id,
};

/// @brief Selects the vendor extension for a BDA device, reporting each model once.
class BdaVendorExtensions final {
public:
    /// @brief Reads the driver signal; nothing when the driver does not answer.
    using SignalReader = std::function<std::optional<application::SignalReading>()>;
    /// @brief Receives a capability notice without an instance identifier.
    using NoticeSink = std::function<void(BdaNotice)>;

    /// @brief Initializes the registry with an optional notice receiver.
    explicit BdaVendorExtensions(NoticeSink notice = {}) : notice_(std::move(notice)) {}

    /// @brief Sets the receiver of future notices; an empty receiver disables them.
    /// @details Notices that arose before registration are not replayed.
    void set_notice(NoticeSink notice);

    /// @brief Reads a model identifier; malformed paths report one notice.
    [[nodiscard]] std::optional<BdaDeviceId> identify(std::string_view path);

    /// @brief Makes the extension of a model, falling back to lock-only generic reception.
    /// @param device_path The driver's device path, used only for registry lookup.
    /// @param signal The reader of the current driver signal.
    [[nodiscard]] std::unique_ptr<application::VendorExtension> open(std::string_view device_path, SignalReader signal);

    /// @brief Gets the process registry shared across tuner openings.
    [[nodiscard]] static BdaVendorExtensions& shared();

private:
    std::mutex mutex_;
    std::set<std::optional<BdaDeviceId>> reported_;
    NoticeSink notice_;
    bool malformed_reported_ = false;
};

} // namespace qven::adapters
