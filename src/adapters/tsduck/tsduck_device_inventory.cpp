#include "adapters/tsduck/tsduck_device_inventory.hpp"

#include <thread>
#include <utility>

#include "tsDeliverySystem.h"
#include "tsDuckContext.h"
#include "tsNullReport.h"
#include "tsTunerBase.h"
#include "tsUString.h"

namespace qvn::adapters {
namespace {

/// @brief Reads TSDuck device metadata on the current thread.
/// @param platform The platform role.
/// @return The device list or an enumeration failure.
std::expected<std::vector<application::TunerDevice>, application::TunerError> read_devices(const TsduckPlatform& platform)
{
    const auto thread = platform.enter_thread(NULLREP);
    ts::DuckContext duck(&NULLREP);
    ts::TunerPtrVector tuners;
    if (!ts::TunerBase::GetAllTuners(duck, tuners)) { return std::unexpected(application::TunerError::failed); }
    std::vector<application::TunerDevice> devices;
    for (const ts::TunerPtr& tuner : tuners) {
        application::TunerDevice device{tuner->deviceName().toUTF8(), tuner->deviceInfo().toUTF8(), {}};
        if (const auto id = platform.identify(tuner->devicePath().toUTF8())) {
            device.vendor_id = id->vendor;
            device.product_id = id->product;
        }
        for (const ts::DeliverySystem system : tuner->deliverySystems().toList()) {
            device.systems.push_back(ts::DeliverySystemEnum().name(system).toUTF8());
        }
        devices.push_back(std::move(device));
    }
    return devices;
}

} // namespace

TsduckDeviceInventory::TsduckDeviceInventory(std::shared_ptr<const TsduckPlatform> platform)
    : TsduckDeviceInventory(std::move(platform), read_devices) {}

TsduckDeviceInventory::TsduckDeviceInventory(std::shared_ptr<const TsduckPlatform> platform, Reader reader)
    : platform_(std::move(platform)), reader_(std::move(reader))
{
    if (!platform_ || !reader_) { throw std::invalid_argument("inventory dependencies"); }
}

std::expected<std::vector<application::TunerDevice>, application::TunerError> TsduckDeviceInventory::list() const
{
    std::expected<std::vector<application::TunerDevice>, application::TunerError> result =
        std::unexpected(application::TunerError::failed);
    // COM initialization is local to the listing thread.
    std::jthread([this, &result] {
        try {
            result = reader_(*platform_);
        } catch (const std::exception&) {
            result = std::unexpected(application::TunerError::failed);
        } catch (...) {
            result = std::unexpected(application::TunerError::failed);
        }
    }).join();
    return result;
}

} // namespace qvn::adapters
