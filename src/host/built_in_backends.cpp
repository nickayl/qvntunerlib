#include "host/backend_catalogue.hpp"

#include <utility>

#if defined(QVN_HAS_TSDUCK)
#include "adapters/tsduck/tsduck_backend.hpp"
#endif
#if defined(QVN_HAS_HDHOMERUN)
#include "adapters/hdhomerun/hdhomerun_backend.hpp"
#endif
#if defined(QVN_HAS_SATIP)
#include "adapters/satip/satip_backend.hpp"
#endif
#if defined(QVN_HAS_USBHOST)
#include "adapters/usbhost/usbhost_backend.hpp"
#endif

namespace qvn::host {

namespace {

// One line a backend: its name, and the leaf of TunerBackend that takes a BackendRequest.
template <typename Backend>
void add(BackendCatalogue& catalogue, const char* name)
{
    catalogue.add(name, [](application::BackendRequest request) { return std::make_unique<Backend>(std::move(request)); });
}

} // namespace

void BuiltInBackends::add_to([[maybe_unused]] BackendCatalogue& catalogue) const
{
#if defined(QVN_HAS_TSDUCK)
    add<adapters::TsduckBackend>(catalogue, "tsduck");
    add<adapters::TsFileBackend>(catalogue, "recording");
#endif
#if defined(QVN_HAS_HDHOMERUN)
    add<adapters::HdHomeRunBackend>(catalogue, "hdhomerun");
#endif
#if defined(QVN_HAS_SATIP)
    add<adapters::SatIpBackend>(catalogue, "satip");
#endif
#if defined(QVN_HAS_USBHOST)
    add<adapters::UsbHostBackend>(catalogue, "usbhost");
#endif
}

} // namespace qvn::host