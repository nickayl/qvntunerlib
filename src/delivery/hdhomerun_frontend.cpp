#include "delivery/hdhomerun_frontend.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace qvn::delivery {

namespace {

constexpr auto json = "application/json";
constexpr std::size_t longest_host = 255;

} // namespace

HdHomeRunFrontend::HdHomeRunFrontend(DeviceIdentity device, const application::LineupSource& lineup,
    std::shared_ptr<spdlog::logger> logger)
    : DeliveryFrontend(std::move(logger)), device_(std::move(device)), lineup_(lineup)
{
}

HdHomeRunFrontend::~HdHomeRunFrontend()
{
    // The routes read members of this leaf: serving ends before they go.
    stop();
}

void HdHomeRunFrontend::mount(httplib::Server& server)
{
    server.Get("/discover.json", [this](const httplib::Request& request, httplib::Response& response) {
        const auto device = device_reached_by(request);
        if (!device) {
            response.status = httplib::StatusCode::BadRequest_400;
            return;
        }
        response.set_content(documents_.discover(*device), json);
    });
    server.Get("/lineup.json", [this](const httplib::Request& request, httplib::Response& response) {
        const auto device = device_reached_by(request);
        if (!device) {
            response.status = httplib::StatusCode::BadRequest_400;
            return;
        }
        const auto services = lineup_.services();
        response.set_content(documents_.lineup(*device, services), json);
    });
    server.Get("/lineup_status.json", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(R"({"ScanInProgress":0,"ScanPossible":1,"Source":"Antenna","SourceList":["Antenna"]})", json);
    });
}

std::optional<DeviceIdentity> HdHomeRunFrontend::device_reached_by(const httplib::Request& request) const
{
    const std::string host = request.get_header_value("Host");
    const bool address = !host.empty() && host.size() <= longest_host && std::ranges::all_of(host, [](char each) {
        const auto code = static_cast<unsigned char>(each);
        return std::isalnum(code) != 0 || each == '.' || each == ':' || each == '-' || each == '[' || each == ']';
    });
    if (!address) {
        log().warn("An HDHomeRun request named a host that is no address and was refused.");
        return std::nullopt;
    }

    DeviceIdentity reached = device_;
    reached.base_url = "http://" + host;
    return reached;
}

} // namespace qvn::delivery