#include "delivery/native_api_frontend.hpp"

#include <array>
#include <algorithm>
#include <format>
#include <spdlog/spdlog.h>
#include <optional>
#include <thread>
#include <utility>

#include "delivery/json_text.hpp"
#include "delivery/lineup_origin_text.hpp"
#include "delivery/recording_lease_documents.hpp"

namespace qvn::delivery {

namespace {

constexpr const char* json = "application/json";
constexpr std::string_view bearer = "Bearer ";

std::string described(const application::ScanStatus& status)
{
    std::string issues = "[";
    for (const auto& issue : status.issues) {
        if (issues.size() > 1) {
            issues += ',';
        }
        const auto plp = issue.multiplex.plp ? std::to_string(static_cast<unsigned>(issue.multiplex.plp->value())) : "null";
        issues += std::format(R"({{"frequency":{},"delivery":"{}","plp":{},"code":"{}"}})",
            issue.multiplex.frequency.hertz(), application::code_of(issue.multiplex.delivery), plp, application::code_of(issue.reason));
    }
    issues += ']';
    std::string band = "[";
    for (const auto& entry : status.band) {
        if (band.size() > 1) { band += ','; }
        band += std::format(R"({{"frequency":{},"channels":{}}})", entry.frequency.hertz(),
            entry.channels ? std::to_string(*entry.channels) : "null");
    }
    band += ']';
    std::string preview = "[";
    for (const auto& name : status.preview) {
        if (preview.size() > 1) { preview += ','; }
        preview += JsonText().quoted(name);
    }
    preview += ']';
    const auto resumed = status.resumed_from ? std::to_string(*status.resumed_from) : "null";
    return std::format(R"({{"running":{},"asked":{},"total":{},"services":{},"outcome":"{}","resumedFrom":{},"issues":{},"band":{},"preview":{},"generation":{}}})",
        status.running, status.asked, status.total, status.services, application::code_of(status.outcome), resumed, issues, band, preview, status.generation);
}

std::string usb_id(std::optional<std::uint16_t> id)
{
    return id && *id != 0 ? std::format("\"{:04x}\"", *id) : "null";
}
std::string refused(std::string_view code)
{
    return std::format(R"({{"code":"{}"}})", code);
}

} // namespace

NativeApiFrontend::NativeApiFrontend(const application::GuideSource& guide, const application::LineupSource& lineup,
    application::ScanControl& scans, application::RecordingLeases& recordings, std::string token, const application::SignalReadings& signal, const application::DeviceInventory& devices,
    std::shared_ptr<spdlog::logger> logger,
    std::chrono::milliseconds signal_pace, LogFailures log_failures)
    : HttpDeliveryFrontend(std::move(logger)), guide_(guide), lineup_(lineup), scans_(scans), recordings_(recordings), token_(std::move(token)), signal_(signal),
      devices_(devices), signal_pace_(signal_pace), log_failures_(std::move(log_failures))
{
}

NativeApiFrontend::~NativeApiFrontend()
{
    // Stop before destroying route dependencies.
    stop();
}

std::string_view NativeApiFrontend::log_route(const httplib::Request& request) const
{
    constexpr std::array<std::string_view, 7> routes{"/api/v1/guide.xml", "/api/v1/health", "/api/v1/lineup",
        "/api/v1/devices", "/api/v1/signal", "/api/v1/scan", "/api/v1/recordings/leases"};
    if (request.path.starts_with("/api/v1/recordings/leases/")) {
        return "/api/v1/recordings/leases/<id>";
    }
    return std::ranges::contains(routes, std::string_view(request.path)) ? std::string_view(request.path) : "<unmatched>";
}

void NativeApiFrontend::mount(httplib::Server& server)
{
    server.Get("/api/v1/guide.xml", [this](const httplib::Request&, httplib::Response& response) {
        const std::string document = guide_.document();
        SPDLOG_LOGGER_DEBUG(&log(), "The guide was served: {} bytes.", document.size());
        response.set_content(document, "application/xml; charset=utf-8");
    });
    server.Get("/api/v1/health", [this](const httplib::Request&, httplib::Response& response) {
        auto document = std::format(R"({{"status":"ok","api":1,"lineup":"{}","version":"{}"}})", code_of(lineup_.origin()), product_version);
        if (const auto refusal = scans_.status().start_refusal) {
            document.insert(document.size() - 1, std::format(R"(,"scanRefusal":"{}")", application::code_of(*refusal)));
        }
        if (log_failures_) {
            if (const auto count = log_failures_(); count != 0) {
                document.insert(document.size() - 1, std::format(R"(,"logFailures":{})", count));
            }
        }
        response.set_content(std::move(document), json);
    });
    server.Get("/api/v1/lineup", [this](const httplib::Request&, httplib::Response& response) {
        std::string document = "[";
        for (const application::NumberedService& listed : lineup_.services()) {
            if (document.size() > 1) {
                document += ',';
            }
            document += std::format(R"({{"number":{},"name":{},"originalNetwork":{},"transportStream":{},"service":{}}})",
                listed.number, JsonText().quoted(listed.service.name), listed.service.original_network,
                listed.service.transport_stream, listed.service.service.value());
        }
        document += ']';
        response.set_content(document, json);
    });
    server.Get("/api/v1/devices", [this](const httplib::Request&, httplib::Response& response) {
        const auto devices = devices_.list();
        if (!devices) {
            SPDLOG_LOGGER_WARN(&log(), "Tuner inventory failed: {}.", application::code_of(devices.error()));
            response.status = httplib::StatusCode::ServiceUnavailable_503;
            response.set_content(std::format(R"({{"code":{}}})", JsonText().quoted(application::code_of(devices.error()))), json);
            return;
        }
        SPDLOG_LOGGER_DEBUG(&log(), "{} tuners were listed.", devices->size());
        std::string document = "[";
        for (const application::TunerDevice& device : *devices) {
            if (document.size() > 1) {
                document += ',';
            }
            std::string systems;
            for (const std::string& system : device.systems) {
                systems += (systems.empty() ? "" : ",") + JsonText().quoted(system);
            }
            document += std::format(R"({{"name":{},"detail":{},"systems":[{}],"vendorId":{},"productId":{}}})", JsonText().quoted(device.name),
                JsonText().quoted(device.detail), systems, usb_id(device.vendor_id), usb_id(device.product_id));
        }
        document += ']';
        response.set_content(document, json);
    });
    server.Get("/api/v1/signal", [this](const httplib::Request& request, httplib::Response& response) {
        if (request.get_header_value("Accept").find("text/event-stream") == std::string::npos) {
            response.set_content(signal_document(), json);
            return;
        }
        response.set_header("Cache-Control", "no-store");
        response.set_chunked_content_provider("text/event-stream", [this, first = true](std::size_t, httplib::DataSink& sink) mutable {
            if (!first) {
                std::this_thread::sleep_for(signal_pace_);
            }
            first = false;
            const std::string event = "data: " + signal_document() + "\n\n";
            return sink.write(event.data(), event.size());
        });
    });
    server.Get("/api/v1/recordings/leases", [this](const httplib::Request& request, httplib::Response& response) {
        if (!permits_recordings(request, response)) {
            return;
        }
        std::string document = "[";
        for (const auto& lease : recordings_.list()) {
            if (document.size() > 1) {
                document += ',';
            }
            document += RecordingLeaseDocuments().render(lease);
        }
        document += ']';
        response.set_content(document, json);
    });
    server.Post("/api/v1/recordings/leases", [this](const httplib::Request& request, httplib::Response& response) {
        if (!permits_recordings(request, response)) {
            return;
        }
        const RecordingLeaseDocuments documents;
        const auto channel = documents.channel(request.body);
        if (!channel) {
            response.status = httplib::StatusCode::BadRequest_400;
            response.set_content(refused("recording.invalid"), json);
            return;
        }
        const auto lease = recordings_.take(*channel);
        if (!lease) {
            documents.refuse(lease.error(), response);
            return;
        }
        response.status = httplib::StatusCode::Created_201;
        response.set_content(documents.render(*lease), json);
    });
    server.Delete(R"(/api/v1/recordings/leases/([^/]+))", [this](const httplib::Request& request, httplib::Response& response) {
        if (!permits_recordings(request, response)) {
            return;
        }
        static_cast<void>(recordings_.release(request.matches[1].str()));
        response.status = httplib::StatusCode::NoContent_204;
    });
    server.Get("/api/v1/scan", [this](const httplib::Request&, httplib::Response& response) {
        response.set_content(described(scans_.status()), json);
    });
    server.Post("/api/v1/scan", [this](const httplib::Request& request, httplib::Response& response) {
        if (!permits_scan(request, response)) {
            return;
        }
        if (const auto started = scans_.start(); !started) {
            SPDLOG_LOGGER_INFO(&log(), "A scan was not started: {}.", application::code_of(started.error()));
            switch (started.error()) {
            case application::ScanStartError::already_running:
            case application::ScanStartError::tuner_busy:
            case application::ScanStartError::generation_exhausted:
                response.status = httplib::StatusCode::Conflict_409;
                break;
            case application::ScanStartError::persistence_refused:
            case application::ScanStartError::worker_unavailable:
                response.status = httplib::StatusCode::ServiceUnavailable_503;
                break;
            }
            response.set_content(refused(application::code_of(started.error())), json);
            return;
        }
        SPDLOG_LOGGER_INFO(&log(), "A scan was started.");
        response.status = httplib::StatusCode::Accepted_202;
        response.set_content(described(scans_.status()), json);
    });
    server.Delete("/api/v1/scan", [this](const httplib::Request& request, httplib::Response& response) {
        if (!permits_scan(request, response)) { return; }
        scans_.request_stop();
        response.status = httplib::StatusCode::NoContent_204;
    });
}

bool NativeApiFrontend::permits_scan(const httplib::Request& request, httplib::Response& response) const
{
    if (carries_token(request)) { return true; }
    SPDLOG_LOGGER_WARN(&log(), "A scan control request without the token was refused.");
    response.status = token_.empty() ? httplib::StatusCode::Forbidden_403 : httplib::StatusCode::Unauthorized_401;
    response.set_content(refused(token_.empty() ? "scan.disabled" : "token.invalid"), json);
    return false;
}

std::string NativeApiFrontend::signal_document() const
{
    const auto measure = [](const std::optional<application::SignalMeasure>& value) {
        return value ? std::format(R"({{"value":{},"unit":"{}"}})", value->value, application::code_of(value->unit)) : std::string("null");
    };
    std::string document = "[";
    for (std::size_t tuner = 0; tuner < signal_.tuners(); ++tuner) {
        if (tuner > 0) {
            document += ',';
        }
        const auto reading = signal_.read(tuner);
        document += reading ? std::format(R"({{"tuner":{},"open":true,"locked":{},"strength":{},"noiseRatio":{},"quality":{}}})", tuner,
                                  reading->locked, measure(reading->strength), measure(reading->noise_ratio), measure(reading->quality))
                            : std::format(R"({{"tuner":{},"open":false}})", tuner);
    }
    document += ']';
    return document;
}

bool NativeApiFrontend::permits_recordings(const httplib::Request& request, httplib::Response& response) const
{
    response.set_header("Cache-Control", "no-store");
    if (token_.empty() || !recordings_.available()) {
        response.status = httplib::StatusCode::Forbidden_403;
        response.set_content(refused("recording.disabled"), json);
        return false;
    }
    if (!carries_token(request)) {
        response.status = httplib::StatusCode::Unauthorized_401;
        response.set_content(refused("token.invalid"), json);
        return false;
    }
    return true;
}

bool NativeApiFrontend::carries_token(const httplib::Request& request) const
{
    if (request.get_header_value_count("Authorization") != 1) {
        return false;
    }
    const std::string sent = request.get_header_value("Authorization");
    if (token_.empty() || sent.size() != bearer.size() + token_.size() || !sent.starts_with(bearer)) {
        return false;
    }
    // Compare every character without an early exit.
    unsigned difference = 0;
    for (std::size_t at = 0; at < token_.size(); ++at) {
        difference |= static_cast<unsigned>(sent[bearer.size() + at] ^ token_[at]);
    }
    return difference == 0;
}

} // namespace qvn::delivery
