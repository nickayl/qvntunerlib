#include "delivery/system_recording_lease_ids.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#else
#include <unistd.h>
#endif

namespace qvn::delivery {

std::optional<std::array<std::uint8_t, 16>> SystemRecordingLeaseIds::next()
{
    std::array<std::uint8_t, 16> bytes{};
#if defined(_WIN32)
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return std::nullopt;
    }
#else
    if (getentropy(bytes.data(), bytes.size()) != 0) {
        return std::nullopt;
    }
#endif
    return bytes;
}

} // namespace qvn::delivery
