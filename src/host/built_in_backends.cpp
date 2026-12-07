#include "host/backend_catalogue.hpp"

#include <utility>
#include <exception>

#if defined(QVN_HAS_TSDUCK)
#include "adapters/tsduck/tsduck_backend.hpp"
#include "adapters/tsduck/tsduck_decoding.hpp"
#if defined(_WIN32)
#include "adapters/tsduck/tsduck_bridge_backend.hpp"
#else
#include "adapters/tsduck/tsduck_platform.hpp"
#include <spdlog/spdlog.h>
#endif
#endif
#if defined(QVN_HAS_HDHOMERUN)
#include "adapters/hdhomerun/hdhomerun_backend.hpp"
#endif
#if defined(QVN_HAS_SATIP)
#include "adapters/satip/satip_backend.hpp"
#if defined(_WIN32) && !defined(_MSC_VER)
#include "adapters/satip/satip_bridge.hpp"
#endif
#endif
#if defined(QVN_HAS_USBHOST)
#include "adapters/usbhost/usbhost_backend.hpp"
#endif

namespace qvn::host {

namespace {

#if defined(QVN_HAS_TSDUCK) && !defined(_WIN32)
/// @brief Reports native stream outcomes through the host logger.
/// @details The host installs the spdlog error handler before composition.
class NativeStreamDiagnostic final : public application::StreamDiagnostic {
public:
    /// @brief Initializes the diagnostic sink.
    /// @param logger The host logger.
    explicit NativeStreamDiagnostic(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}
    /// @inheritdoc
    void ended() noexcept override
    {
        SPDLOG_LOGGER_DEBUG(logger_, "TSDuck stream ended.");
    }
    /// @inheritdoc
    void failed(application::TunerError reason) noexcept override
    {
        SPDLOG_LOGGER_WARN(logger_, "TSDuck stream failed: {}.", application::code_of(reason));
    }
private:
    std::shared_ptr<spdlog::logger> logger_;
};
#endif

template <typename Backend>
void add(BackendCatalogue& catalogue, const char* name, std::shared_ptr<const application::MultiplexDecoding> decoding,
    std::shared_ptr<application::StreamDiagnostic> diagnostic = {})
{
    catalogue.add(name, [decoding = std::move(decoding), diagnostic = std::move(diagnostic)](application::BackendRequest request) {
        request.decoding = decoding;
        request.stream_diagnostic = diagnostic;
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
#if defined(_WIN32)
    add<adapters::TsduckBridgeBackend>(catalogue, "tsduck", decoding);
#else
    auto platform = std::shared_ptr<adapters::TsduckPlatform>(adapters::TsduckPlatform::create());
    auto diagnostic = std::make_shared<NativeStreamDiagnostic>(spdlog::default_logger());
    catalogue.add("tsduck", [decoding, platform, diagnostic](application::BackendRequest request) {
        request.decoding = decoding;
        request.stream_diagnostic = diagnostic;
        return std::make_unique<adapters::TsduckBackend>(std::move(request), platform);
    });
#endif
#if defined(_WIN32)
    add<adapters::TsFileBackend>(catalogue, "recording", decoding);
#else
    add<adapters::TsFileBackend>(catalogue, "recording", decoding, diagnostic);
#endif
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

std::expected<void, std::string> BuiltInBackends::verify_runtime() const
{
    BackendCatalogue catalogue;
    const auto composed = add_to(catalogue);
    if (!composed) {
        return std::unexpected(composed.error());
    }
    if (catalogue.names().empty()) {
        return std::unexpected("No tuner backend is available");
    }
#if defined(QVN_HAS_SATIP) && defined(_WIN32) && !defined(_MSC_VER)
    try {
        const adapters::SatIpBridge bridge;
    } catch (const std::exception& error) {
        return std::unexpected(std::string(error.what()));
    }
#endif
    return {};
}

} // namespace qvn::host
