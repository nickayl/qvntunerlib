#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "application/channel_numbering.hpp"

namespace qvn::delivery {

/// @brief Describes the tuner device an HDHomeRun client is told it found.
struct DeviceIdentity {
    /// @brief The eight hexadecimal digits a client keeps the device by.
    std::string device_id;
    /// @brief The name a person reads.
    std::string friendly_name;
    /// @brief The address clients reach the device at, without a trailing slash.
    std::string base_url;
    /// @brief The tuners the device shares.
    std::size_t tuner_count;
};

/// @brief Writes the documents an HDHomeRun client reads from a tuner device.
class HdHomeRunDocuments final {
public:
    /// @brief Writes `discover.json`.
    /// @param device The device.
    /// @return The document, in UTF-8.
    [[nodiscard]] std::string discover(const DeviceIdentity& device) const;

    /// @brief Writes `lineup.json`.
    /// @param device The device.
    /// @param services The numbered services, in the order they are listed.
    /// @return The document, in UTF-8: each service under its number, named as announced or by its
    /// identifiers when it announces no name, and streamed from `/auto/v<number>`.
    [[nodiscard]] std::string lineup(const DeviceIdentity& device, std::span<const application::NumberedService> services) const;

private:
    [[nodiscard]] std::string quoted(std::string_view text) const;
};

} // namespace qvn::delivery