#include "delivery/satip_announcement.hpp"

#include <chrono>
#include <format>
#include <set>

namespace qvn::delivery {
namespace {

constexpr std::string_view device_type = "urn:ses-com:device:SatIPServer:1";
constexpr auto multicast = "239.255.255.250";

} // namespace

SatIpDeviceDescription::SatIpDeviceDescription(std::uint32_t device_id, std::uint16_t rtsp_port, std::string capabilities)
    : uuid_(std::format("uuid:3c696e70-0000-4000-8000-0000{:08x}", device_id)), port_(rtsp_port), capabilities_(std::move(capabilities)) {}

std::optional<SatIpDeviceDescription> SatIpDeviceDescription::make(std::uint32_t device_id, std::uint16_t rtsp_port,
    const application::CarrierPlan& plan, std::size_t tuners)
{
    class CapabilityReader final : public domain::MultiplexVisitor<std::string_view> {
    public:
        std::string_view visit(const domain::TerrestrialMultiplex& multiplex) override
        {
            return multiplex.generation() == domain::TerrestrialGeneration::second ? "DVBT2" : "DVBT";
        }
        std::string_view visit(const domain::CableMultiplex&) override { return "DVBC"; }
        std::string_view visit(const domain::SatelliteMultiplex&) override { return {}; }
        std::string_view visit(const domain::AtscMultiplex&) override { return {}; }
    } reader;
    std::set<std::string_view> capabilities;
    for (const auto& carrier : plan.carriers()) {
        if (const auto capability = carrier->accept(reader); !capability.empty()) {
            capabilities.insert(capability);
        }
    }
    if (capabilities.empty() || tuners == 0 || rtsp_port == 0) {
        return std::nullopt;
    }
    std::string advertised;
    for (const auto capability : capabilities) {
        if (!advertised.empty()) {
            advertised += ',';
        }
        advertised += std::format("{}-{}", capability, tuners);
    }
    return SatIpDeviceDescription(device_id, rtsp_port, std::move(advertised));
}

std::string SatIpDeviceDescription::xml() const
{
    return std::format("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<root xmlns=\"urn:schemas-upnp-org:device-1-0\" xmlns:satip=\"urn:ses-com:satip\">"
        "<specVersion><major>1</major><minor>0</minor></specVersion><device>"
        "<deviceType>{}</deviceType><friendlyName>Quven tuner</friendlyName><manufacturer>Quven</manufacturer>"
        "<modelName>qvntuner</modelName><UDN>{}</UDN><satip:X_SATIPCAP>{}</satip:X_SATIPCAP>"
        "<satip:X_SATIPRTSPPORT>{}</satip:X_SATIPRTSPPORT></device></root>", device_type, uuid_, capabilities_, port_);
}

std::string SatIpDeviceDescription::notification(std::string_view location, bool alive) const
{
    const auto present = alive ? std::format("CACHE-CONTROL: max-age=60\r\nLOCATION: {}\r\nSERVER: qvntuner UPnP/1.0 SATIP/1.2\r\n", location) : "";
    return std::format("NOTIFY * HTTP/1.1\r\nHOST: {}:1900\r\nNT: {}\r\nNTS: ssdp:{}\r\nUSN: {}::{}\r\n{}\r\n",
        multicast, device_type, alive ? "alive" : "byebye", uuid_, device_type, present);
}

SatIpAnnouncement::SatIpAnnouncement(SatIpDeviceDescription device, const std::string& host, std::uint16_t http_port)
    : device_(std::move(device))
{
    const auto peer = UdpSocket::address(multicast, 1900);
    if (!peer || !socket_.valid() || host.starts_with("127.")) {
        return;
    }
    peer_ = *peer;
    const auto local = host == "0.0.0.0" ? UdpSocket::local_address_towards(peer_) : std::optional{host};
    if (!local || !socket_.bind(*local, 0)) {
        return;
    }
    location_ = std::format("http://{}:{}/satip.xml", *local, http_port);
    const auto datagram = device_.notification(location_, true);
    started_ = socket_.send(std::span(reinterpret_cast<const std::uint8_t*>(datagram.data()), datagram.size()), peer_);
    if (started_) {
        worker_ = std::jthread([this](std::stop_token stop) {
            using namespace std::chrono_literals;
            auto next = std::chrono::steady_clock::now() + 30s;
            while (!stop.stop_requested()) {
                std::this_thread::sleep_for(100ms);
                if (std::chrono::steady_clock::now() >= next) {
                    const auto message = device_.notification(location_, true);
                    socket_.send(std::span(reinterpret_cast<const std::uint8_t*>(message.data()), message.size()), peer_);
                    next = std::chrono::steady_clock::now() + 30s;
                }
            }
        });
    }
}

SatIpAnnouncement::~SatIpAnnouncement()
{
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    if (started_) {
        const auto message = device_.notification(location_, false);
        socket_.send(std::span(reinterpret_cast<const std::uint8_t*>(message.data()), message.size()), peer_);
    }
}

} // namespace qvn::delivery
