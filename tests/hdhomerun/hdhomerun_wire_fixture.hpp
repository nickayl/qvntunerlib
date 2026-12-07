#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace qvn::testing {

/// @brief Builds known HDHomeRun frames using an independent bitwise checksum.
class HdHomeRunWireFixture final {
public:
    using Bytes = std::vector<std::uint8_t>;

    [[nodiscard]] std::uint32_t checksum(std::span<const std::uint8_t> bytes) const
    {
        std::uint32_t crc = 0xffffffffu;
        for (const auto byte : bytes) {
            crc ^= byte;
            for (unsigned bit = 0; bit < 8; ++bit) {
                crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
            }
        }
        return ~crc;
    }

    [[nodiscard]] Bytes frame(std::uint16_t type, std::span<const std::uint8_t> payload) const
    {
        Bytes bytes{static_cast<std::uint8_t>(type >> 8), static_cast<std::uint8_t>(type),
            static_cast<std::uint8_t>(payload.size() >> 8), static_cast<std::uint8_t>(payload.size())};
        bytes.insert(bytes.end(), payload.begin(), payload.end());
        const auto crc = checksum(bytes);
        for (unsigned shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<std::uint8_t>(crc >> shift));
        }
        return bytes;
    }

    void text(Bytes& payload, std::uint8_t tag, std::string_view value) const
    {
        payload.push_back(tag);
        payload.push_back(static_cast<std::uint8_t>(value.size() + 1));
        payload.insert(payload.end(), value.begin(), value.end());
        payload.push_back(0);
    }
};

} // namespace qvn::testing
