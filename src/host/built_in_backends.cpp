#include "host/backend_catalogue.hpp"

#include <utility>

#if defined(QVN_HAS_TSDUCK)
#include "adapters/tsduck/tsduck_backend.hpp"
#include "adapters/tsduck/tsduck_decoding.hpp"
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

template <typename Backend>
void add(BackendCatalogue& catalogue, const char* name, std::shared_ptr<const application::MultiplexDecoding> decoding)
{
    catalogue.add(name, [decoding = std::move(decoding)](application::BackendRequest request) {
        request.decoding = decoding;
        return std::make_unique<Backend>(std::move(request));
    });
}

} // namespace

std::expected<bool, std::string> BuiltInBackends::add_to([[maybe_unused]] BackendCatalogue& catalogue) const
{
    std::shared_ptr<const application::MultiplexDecoding> decoding;
#if defined(QVN_HAS_TSDUCK)
    const auto opened = adapters::TsduckDecoding::open();
    if (!opened) {
        return std::unexpected(opened.error());
    }
    decoding = *opened;
    add<adapters::TsduckBackend>(catalogue, "tsduck", decoding);
    add<adapters::TsFileBackend>(catalogue, "recording", decoding);
#endif
#if defined(QVN_HAS_HDHOMERUN)
    add<adapters::HdHomeRunBackend>(catalogue, "hdhomerun", decoding);
#endif
#if defined(QVN_HAS_SATIP)
    add<adapters::SatIpBackend>(catalogue, "satip", decoding);
#endif
#if defined(QVN_HAS_USBHOST)
    add<adapters::UsbHostBackend>(catalogue, "usbhost", decoding);
#endif
    return static_cast<bool>(decoding);
}

} // namespace qvn::host
