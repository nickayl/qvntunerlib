#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace qvn::delivery {

/// @brief Reads the discovery requests of HDHomeRun clients and writes the reply of one device.
class HdHomeRunDiscovery final {
public:
    /// @brief The UDP port clients broadcast their request to.
    static constexpr std::uint16_t port = 65001;

    /// @brief The longest address a reply carries.
    static constexpr std::size_t longest_base_url = 127;

    /// @brief Makes the codec of one device.
    /// @param device_id The identifier of the device, never the wildcard.
    /// @param tuner_count The tuners the device shares, at most 255.
    HdHomeRunDiscovery(std::uint32_t device_id, std::uint8_t tuner_count) noexcept;

    /// @brief Determines whether a datagram is a discovery request this device answers.
    /// @param datagram The bytes received.
    /// @return `true` if the datagram is whole, at most 1460 bytes, carries a right checksum and asks for a tuner, any or this
    /// one; otherwise, `false`.
    [[nodiscard]] bool answers(std::span<const std::uint8_t> datagram) const noexcept;

    /// @brief Writes the reply that announces the device.
    /// @param base_url The address clients reach the device at.
    /// @return The datagram, or none when the address is empty, too long or not plain ASCII.
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> reply(std::string_view base_url) const;

private:
    std::uint32_t device_id_;
    std::uint8_t tuner_count_;
};

} // namespace qvn::delivery
