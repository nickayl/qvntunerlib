#include "delivery/hdhomerun_frontend.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <utility>
#include "delivery/recording_lease_documents.hpp"

namespace qvn::delivery {

namespace {

constexpr auto json = "application/json";
constexpr std::size_t longest_host = 255;
constexpr auto transport_stream = "video/mp2t";
constexpr std::chrono::milliseconds longest_read{1000};

} // namespace

HdHomeRunFrontend::HdHomeRunFrontend(DeviceIdentity device, const application::LineupSource& lineup,
    application::ChannelStreams& streams, application::RecordingLeases& recordings, std::shared_ptr<spdlog::logger> logger)
    : DeliveryFrontend(std::move(logger)), device_(std::move(device)), lineup_(lineup), streams_(streams), recordings_(recordings)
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
    server.Get(R"(/auto/v(\d{1,10}))", [this](const httplib::Request& request, httplib::Response& response) {
        const std::string digits = request.matches[1];
        std::uint32_t number = 0;
        const bool recording = request.has_param("lease");
        if ((!recording && digits.size() > 5) || std::from_chars(digits.data(), digits.data() + digits.size(), number).ec != std::errc{}) {
            response.status = httplib::StatusCode::NotFound_404;
            return;
        }
        const auto query = std::string_view(request.target).substr(request.target.find('?') + 1);
        if (recording && (request.get_param_value_count("lease") != 1 || query != "lease=" + request.get_param_value("lease"))) {
            RecordingLeaseDocuments().refuse(application::ChannelOpenError::lease_unknown, response);
            return;
        }
        auto opened = recording ? recordings_.open(number, request.get_param_value("lease")) : streams_.open(number);
        if (recording) {
            response.set_header("Cache-Control", "no-store");
        }
        if (!opened) {
            if (recording) {
                RecordingLeaseDocuments().refuse(opened.error(), response);
                return;
            }
            const bool unknown = opened.error() == application::ChannelOpenError::unknown_channel;
            response.status = unknown ? httplib::StatusCode::NotFound_404 : httplib::StatusCode::ServiceUnavailable_503;
            if (opened.error() == application::ChannelOpenError::tuner_busy) {
                response.set_header("X-HDHomeRun-Error", "805 All Tuners In Use");
            }
            log().warn("Channel {} was not opened: {}.", number, application::code_of(opened.error()));
            return;
        }

        log().info("Channel {} opened for a {}.", number, recording ? "recording" : "viewer");
        const auto stream = std::make_shared<std::unique_ptr<application::ChannelStream>>(std::move(*opened));
        response.set_chunked_content_provider(
            transport_stream,
            [this, stream, number, recording](std::size_t, httplib::DataSink& sink) {
                auto bytes = (*stream)->read(longest_read);
                if (bytes) {
                    return sink.write(reinterpret_cast<const char*>(bytes->data()), bytes->size());
                }
                if (bytes.error() == application::StreamEnd::idle) {
                    return sink.is_writable();
                }
                log().info("Channel {} ended for a {}: {}.", number, recording ? "recording" : "viewer", application::code_of(bytes.error()));
                sink.done();
                return true;
            },
            [this, stream, number, recording](bool) {
                // The tuner goes back when the answer ends, not when the connection does.
                stream->reset();
                log().debug("Channel {} stream closed for a {}.", number, recording ? "recording" : "viewer");
            });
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
