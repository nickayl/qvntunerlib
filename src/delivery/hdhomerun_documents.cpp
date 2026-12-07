#include "delivery/hdhomerun_documents.hpp"

#include <format>

#include "delivery/json_text.hpp"

namespace qvn::delivery {

std::string HdHomeRunDocuments::discover(const DeviceIdentity& device) const
{
    return std::format(
        "{{\"FriendlyName\":{},\"ModelNumber\":\"QVNTUNER\",\"FirmwareName\":\"qvntuner\",\"DeviceID\":{},"
        "\"TunerCount\":{},\"BaseURL\":{},\"LineupURL\":{}}}",
        JsonText().quoted(device.friendly_name), JsonText().quoted(device.device_id), device.tuner_count, JsonText().quoted(device.base_url),
        JsonText().quoted(device.base_url + "/lineup.json"));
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
        document += std::format("{{\"GuideNumber\":\"{}\",\"GuideName\":{},\"URL\":{}}}", given.number, JsonText().quoted(name),
            JsonText().quoted(std::format("{}/auto/v{}", device.base_url, given.number)));
    }
    document += ']';
    return document;
}

} // namespace qvn::delivery
