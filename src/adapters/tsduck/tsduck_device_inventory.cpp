#include "adapters/tsduck/tsduck_device_inventory.hpp"

#include <thread>

#include "tsCOM.h"
#include "tsDeliverySystem.h"
#include "tsDuckContext.h"
#include "tsNullReport.h"
#include "tsTunerBase.h"
#include "tsUString.h"

namespace qvn::adapters {

std::vector<application::TunerDevice> TsduckDeviceInventory::list() const
{
    std::vector<application::TunerDevice> devices;
    // A thread of its own: on Windows the listing is COM, whose state belongs to the thread.
    std::jthread([&devices] {
        try {
#if defined(TS_WINDOWS)
            const ts::COM com(NULLREP);
#endif
            ts::DuckContext duck(&NULLREP);
            ts::TunerPtrVector tuners;
            if (!ts::TunerBase::GetAllTuners(duck, tuners)) {
                return;
            }
            for (const ts::TunerPtr& tuner : tuners) {
                application::TunerDevice device{tuner->deviceName().toUTF8(), tuner->deviceInfo().toUTF8(), {}};
                for (const ts::DeliverySystem system : tuner->deliverySystems().toList()) {
                    device.systems.push_back(ts::DeliverySystemEnum().name(system).toUTF8());
                }
                devices.push_back(std::move(device));
            }
        } catch (...) { devices.clear(); }
    }).join();
    return devices;
}

} // namespace qvn::adapters
