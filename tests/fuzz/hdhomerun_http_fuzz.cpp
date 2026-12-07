#include "delivery/hdhomerun_frontend.hpp"
#include "frontend_probe.hpp"
#include "frontend_roles.hpp"

using namespace qvn::delivery;
using namespace qvn::delivery::testing;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    if (size > HttpDeliveryFrontend::largest_body + 8192) {
        return 0;
    }
    struct Rig {
        Lineup lineup;
        Viewers viewers;
        Recordings recordings;
        HdHomeRunFrontend frontend{DeviceIdentity{"10AB12CD", "Fake", "", 1}, lineup, viewers, recordings,
            std::make_shared<spdlog::logger>("fuzz")};
        FrontendProbe probe{frontend};
    };
    static Rig rig;
    rig.probe.exercise({data, size});
    return 0;
}
