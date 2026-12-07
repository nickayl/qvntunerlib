#include "delivery/hdhomerun_discovery.hpp"

#include <algorithm>
#include <array>

namespace qvn::delivery {

namespace {

constexpr std::uint16_t discover_request = 0x0002;
constexpr std::uint16_t discover_reply = 0x0003;
constexpr std::uint8_t tag_device_type = 0x01;
constexpr std::uint8_t tag_device_id = 0x02;
constexpr std::uint8_t tag_multi_type = 0x2D;
constexpr std::size_t maximum_request = 1460;
constexpr std::uint8_t tag_tuner_count = 0x10;
constexpr std::uint8_t tag_base_url = 0x2A;
constexpr std::uint32_t tuner_device_type = 0x00000001;
constexpr std::uint32_t wildcard = 0xFFFFFFFF;
constexpr std::size_t header_length = 4;
constexpr std::size_t checksum_length = 4;

constexpr std::array<std::uint32_t, 256> checksum_table = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t index = 0; index < table.size(); ++index) {
        std::uint32_t value = index;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value & 1u) != 0 ? 0xEDB88320u ^ (value >> 1) : value >> 1;
        }
        table[index] = value;
    }
    return table;
}();

std::uint32_t checksum(std::span<const std::uint8_t> bytes) noexcept
{
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t value : bytes) {
        crc = checksum_table[(crc ^ value) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

std::uint32_t big_endian(std::span<const std::uint8_t> four) noexcept
{
    return (std::uint32_t{four[0]} << 24) | (std::uint32_t{four[1]} << 16) | (std::uint32_t{four[2]} << 8) | four[3];
}

void put_big_endian(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    out.insert(out.end(), {static_cast<std::uint8_t>(value >> 24), static_cast<std::uint8_t>(value >> 16),
                              static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)});
}

} // namespace

HdHomeRunDiscovery::HdHomeRunDiscovery(std::uint32_t device_id, std::uint8_t tuner_count) noexcept
    : device_id_(device_id), tuner_count_(tuner_count)
{
}

bool HdHomeRunDiscovery::answers(std::span<const std::uint8_t> datagram) const noexcept
{
    if (datagram.size() > maximum_request || datagram.size() < header_length + checksum_length || ((datagram[0] << 8) | datagram[1]) != discover_request) {
        return false;
    }
    const std::size_t payload_length = (std::size_t{datagram[2]} << 8) | datagram[3];
    if (datagram.size() != header_length + payload_length + checksum_length) {
        return false;
    }
    const auto sent = datagram.subspan(header_length + payload_length);
    const std::uint32_t little_endian = std::uint32_t{sent[0]} | (std::uint32_t{sent[1]} << 8) | (std::uint32_t{sent[2]} << 16)
        | (std::uint32_t{sent[3]} << 24);
    if (little_endian != checksum(datagram.first(header_length + payload_length))) {
        return false;
    }

    bool has_type = false;
    bool matches_type = false;
    bool has_id = false;
    std::uint32_t device_id = wildcard;
    auto tags = datagram.subspan(header_length, payload_length);
    while (tags.size() >= 2) {
        const std::uint8_t tag = tags[0];
        std::size_t length = tags[1];
        std::size_t consumed = 2;
        if ((length & 0x80u) != 0) {
            if (tags.size() < 3) {
                return false;
            }
            length = (length & 0x7Fu) | (std::size_t{tags[2]} << 7);
            consumed = 3;
        }
        if (tags.size() < consumed + length) {
            return false;
        }
        const auto value = tags.subspan(consumed, length);
        if (tag == tag_device_type || tag == tag_multi_type) {
            if (has_type || length == 0 || length % 4 != 0 || (tag == tag_device_type && length != 4)) {
                return false;
            }
            has_type = true;
            for (std::size_t offset = 0; offset < value.size(); offset += 4) {
                const auto type = big_endian(value.subspan(offset, 4));
                matches_type = matches_type || type == wildcard || type == tuner_device_type;
            }
        } else if (tag == tag_device_id) {
            if (has_id || length != 4) {
                return false;
            }
            has_id = true;
            device_id = big_endian(value);
        }
        tags = tags.subspan(consumed + length);
    }

    // A trailing byte that is no whole tag makes the request malformed.
    return tags.empty() && has_type && matches_type
        && (device_id == wildcard || device_id == device_id_);
}

std::optional<std::vector<std::uint8_t>> HdHomeRunDiscovery::reply(std::string_view base_url) const
{
    const bool plain = std::ranges::all_of(base_url, [](char each) { return each > 0x20 && each < 0x7F; });
    if (base_url.empty() || base_url.size() > longest_base_url || !plain) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> payload{tag_device_type, 4};
    put_big_endian(payload, tuner_device_type);
    payload.insert(payload.end(), {tag_device_id, 4});
    put_big_endian(payload, device_id_);
    payload.insert(payload.end(), {tag_tuner_count, 1, tuner_count_});
    payload.insert(payload.end(), {tag_base_url, static_cast<std::uint8_t>(base_url.size())});
    payload.insert(payload.end(), base_url.begin(), base_url.end());

    std::vector<std::uint8_t> datagram{static_cast<std::uint8_t>(discover_reply >> 8), static_cast<std::uint8_t>(discover_reply),
        static_cast<std::uint8_t>(payload.size() >> 8), static_cast<std::uint8_t>(payload.size())};
    datagram.insert(datagram.end(), payload.begin(), payload.end());
    const std::uint32_t crc = checksum(datagram);
    datagram.insert(datagram.end(), {static_cast<std::uint8_t>(crc), static_cast<std::uint8_t>(crc >> 8),
                                        static_cast<std::uint8_t>(crc >> 16), static_cast<std::uint8_t>(crc >> 24)});
    return datagram;
}

} // namespace qvn::delivery
