// Any datagram a stranger sends to the discovery port.
#include <cstddef>
#include <cstdint>

#include "delivery/hdhomerun_discovery.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const qvn::delivery::HdHomeRunDiscovery device(0x10AB12CD, 1);
    static_cast<void>(device.answers({data, size}));
    static_cast<void>(device.reply({reinterpret_cast<const char*>(data), size}));
    return 0;
}