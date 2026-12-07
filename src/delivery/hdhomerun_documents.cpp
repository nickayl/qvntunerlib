#include "delivery/hdhomerun_documents.hpp"

#include <format>

namespace qvn::delivery {

std::string HdHomeRunDocuments::discover(const DeviceIdentity& device) const
{
    return std::format(
        "{{\"FriendlyName\":{},\"ModelNumber\":\"QVNTUNER\",\"FirmwareName\":\"qvntuner\",\"DeviceID\":{},"
        "\"TunerCount\":{},\"BaseURL\":{},\"LineupURL\":{}}}",
        quoted(device.friendly_name), quoted(device.device_id), device.tuner_count, quoted(device.base_url),
        quoted(device.base_url + "/lineup.json"));
}

std::string HdHomeRunDocuments::lineup(const DeviceIdentity& device, std::span<const application::NumberedService> services) const
{
    std::string document = "[";
    for (const application::NumberedService& given : services) {
        const application::ScannedService& service = given.service;
        const std::string name = service.name.empty()
            ? std::format("{}.{}.{}", service.original_network, service.transport_stream, service.service.value())
            : service.name;
        if (document.size() > 1) {
            document += ',';
        }
        document += std::format("{{\"GuideNumber\":\"{}\",\"GuideName\":{},\"URL\":{}}}", given.number, quoted(name),
            quoted(std::format("{}/auto/v{}", device.base_url, given.number)));
    }
    document += ']';
    return document;
}

// JSON text: quotes, backslashes and control characters escaped, the rest as it stands.
std::string HdHomeRunDocuments::quoted(std::string_view text) const
{
    std::string written = "\"";
    for (const char each : text) {
        const auto code = static_cast<unsigned char>(each);
        if (each == '"' || each == '\\') {
            written += '\\';
            written += each;
        } else if (code < 0x20) {
            written += std::format("\\u{:04x}", code);
        } else {
            written += each;
        }
    }
    written += '"';
    return written;
}

} // namespace qvn::delivery