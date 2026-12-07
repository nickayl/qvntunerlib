#include "adapters/packetinput/packet_batch.hpp"

namespace qvn::adapters {

bool PacketBatch::aligned(std::span<const std::uint8_t> bytes) const noexcept
{
    if (bytes.size() % packet_size != 0) {
        return false;
    }
    for (std::size_t at = 0; at < bytes.size(); at += packet_size) {
        if (bytes[at] != 0x47) {
            return false;
        }
    }
    return true;
}

} // namespace qvn::adapters
