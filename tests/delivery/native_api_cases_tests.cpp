#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "delivery/native_api_frontend.hpp"

using namespace qvn::application;
using qvn::delivery::NativeApiFrontend;

namespace {

nlohmann::json cases()
{
    std::ifstream file(QVN_CONTRACT_DIR "/nativeApiCases.json");
    return nlohmann::json::parse(file);
}

class NoGuide final : public GuideSource {
public:
    std::string document() const override { return "<tv/>"; }
};

class ListedLineup final : public LineupSource {
public:
    std::vector<NumberedService> services() const override { return listed; }
    LineupOrigin origin() const override { return state.load(); }
    std::atomic<LineupOrigin> state{LineupOrigin::empty};

    std::vector<NumberedService> listed;
};

class ListedDevices final : public DeviceInventory {
public:
    std::expected<std::vector<TunerDevice>, qvn::application::TunerError> list() const override
    {
        if (failure) { return std::unexpected(*failure); }
        return present;
    }

    std::vector<TunerDevice> present;
    std::optional<TunerError> failure;
};

class ScriptedScans final : public ScanControl {
public:
    std::expected<void, ScanStartError> start() override
    {
        if (refusal) {
            return std::unexpected(*refusal);
        }
        return {};
    }

    void request_stop() noexcept override { ++stopped; }
    ScanStatus status() const override { return current; }
    std::atomic<unsigned> stopped = 0;

    std::optional<ScanStartError> refusal;
    ScanStatus current;
};

// One served interface over what a case sets.
struct Served {
    Served(std::string token, std::size_t tuners, NativeApiFrontend::LogFailures failures = {})
        : signal(tuners), api(guide, lineup, scans, recordings, std::move(token), signal, devices, std::make_shared<spdlog::logger>("test"), NativeApiFrontend::default_signal_pace, std::move(failures))
    {
        port = api.start("127.0.0.1", 0).value();
    }

    std::string get(const std::string& path)
    {
        const auto answer = httplib::Client("127.0.0.1", port).Get(path);
        REQUIRE(answer);
        REQUIRE(answer->status == 200);
        return answer->body;
    }

    NoGuide guide;
    ListedLineup lineup;
    ScriptedScans scans;
    SignalBoard signal;
    ListedDevices devices;
    DisabledRecordingLeases recordings;
    NativeApiFrontend api;
    std::uint16_t port = 0;
};

ScanOutcome outcome_of(const std::string& code)
{
    for (const ScanOutcome each : {ScanOutcome::none, ScanOutcome::completed, ScanOutcome::interrupted, ScanOutcome::nothing_found}) {
        if (code_of(each) == code) {
            return each;
        }
    }
    throw std::invalid_argument("the cases name an outcome this build does not know: " + code);
}

std::optional<SignalMeasure> measure_of(const nlohmann::json& stated)
{
    if (stated.is_null()) {
        return std::nullopt;
    }
    const std::string unit = stated.at("unit");
    for (const SignalUnit each : {SignalUnit::counter, SignalUnit::percent, SignalUnit::millidecibel}) {
        if (code_of(each) == unit) {
            return SignalMeasure{stated.at("value").get<long long>(), each};
        }
    }
    throw std::invalid_argument("the cases name a unit this build does not know: " + unit);
}

} // namespace

TEST_CASE("The shared cases state this build's version of the interface and its health", "[delivery][api][contract]")
{
    const auto shared = cases();
    std::atomic<std::uint64_t> log_failures{0};
    Served served("", 1, [&] { return log_failures.load(); });

    CHECK(shared.at("api").get<int>() == NativeApiFrontend::version);
    const auto expected_health = [](const nlohmann::json& row) {
        auto body = nlohmann::json::parse(row.at("body").get<std::string>());
        body["version"] = NativeApiFrontend::product_version;
        return body;
    };
    CHECK(nlohmann::json::parse(served.get(shared.at("health").at("path"))) == expected_health(shared.at("health")));
    const std::array origins{LineupOrigin::empty, LineupOrigin::restored, LineupOrigin::scanned};
    const auto& health = shared.at("healthOrigins");
    REQUIRE(health.size() == origins.size());
    for (std::size_t index = 0; index < origins.size(); ++index) {
        served.lineup.state = origins[index];
        CHECK(nlohmann::json::parse(served.get(shared.at("health").at("path"))) == expected_health(health[index]));
    }
    const auto& refusal = shared.at("healthRefusal");
    served.lineup.state = LineupOrigin::restored;
    served.scans.current.start_refusal = ScanStartError::persistence_refused;
    CHECK(nlohmann::json::parse(served.get(refusal.at("path"))) == expected_health(refusal));
    served.scans.current.start_refusal.reset();
    CHECK(nlohmann::json::parse(served.get(refusal.at("path"))) == expected_health(health[1]));
    const auto& logging = shared.at("healthLogFailures");
    served.lineup.state = LineupOrigin::empty;
    log_failures = logging.at("count").get<std::uint64_t>();
    CHECK(nlohmann::json::parse(served.get(logging.at("path"))) == expected_health(logging));
    log_failures = 0;
    CHECK(nlohmann::json::parse(served.get(logging.at("path"))) == expected_health(shared.at("health")));
}

TEST_CASE("A failed inventory is not reported as an empty device list", "[delivery][api][inventory]")
{
    Served served("", 1);
    CHECK(served.get("/api/v1/devices") == "[]");
    served.devices.failure = TunerError::failed;
    const auto answer = httplib::Client("127.0.0.1", served.port).Get("/api/v1/devices");
    REQUIRE(answer);
    CHECK(answer->status == 503);
    CHECK(nlohmann::json::parse(answer->body).at("code") == "tuner.failed");
}

TEST_CASE("Every scan status of the shared cases is written byte for byte", "[delivery][api][contract]")
{
    const auto shared = cases();
    REQUIRE(shared.at("scan").size() >= 4);
    Served served("", 1);
    for (const auto& entry : shared.at("scan")) {
        INFO(entry.at("name").get<std::string>());
        served.scans.current = ScanStatus{entry.at("running"), entry.at("asked"), entry.at("total"), entry.at("services"),
            outcome_of(entry.at("outcome"))};
        served.scans.current.generation = entry.at("generation").get<std::uint64_t>();
        if (entry.contains("resumedFrom") && !entry.at("resumedFrom").is_null()) {
            served.scans.current.resumed_from = entry.at("resumedFrom").get<std::size_t>();
        }
        if (entry.contains("issues")) {
            for (const auto& issue : entry.at("issues")) {
                std::optional<qvn::domain::Plp> pipe;
                if (!issue.at("plp").is_null()) {
                    pipe = *qvn::domain::Plp::from(issue.at("plp").get<int>());
                }
                std::optional<MultiplexDelivery> delivery;
                for (const auto kind : {MultiplexDelivery::dvb_t, MultiplexDelivery::dvb_t2, MultiplexDelivery::dvb_c,
                         MultiplexDelivery::dvb_s, MultiplexDelivery::dvb_s2, MultiplexDelivery::atsc}) {
                    if (code_of(kind) == issue.at("delivery").get<std::string>()) {
                        delivery = kind;
                    }
                }
                std::optional<TunerError> reason;
                for (const auto error : {TunerError::busy, TunerError::no_signal, TunerError::gone, TunerError::failed,
                         TunerError::plp_required, TunerError::plp_unsupported}) {
                    if (code_of(error) == issue.at("code").get<std::string>()) {
                        reason = error;
                    }
                }
                REQUIRE(delivery);
                REQUIRE(reason);
                served.scans.current.issues.push_back({MultiplexKey{
                    *qvn::domain::Frequency::from_hertz(issue.at("frequency").get<std::uint64_t>()), pipe, {}, *delivery, 8'000'000, 0}, *reason});
            }
        }
        for (const auto& group : entry.at("band")) {
            std::optional<std::size_t> channels;
            if (!group.at("channels").is_null()) { channels = group.at("channels").get<std::size_t>(); }
            served.scans.current.band.push_back({*qvn::domain::Frequency::from_hertz(group.at("frequency").get<std::uint64_t>()), channels});
        }
        served.scans.current.preview = entry.at("preview").get<std::vector<std::string>>();
        REQUIRE(served.scans.current.band.size() == served.scans.current.total);
        CHECK(served.get("/api/v1/scan") == entry.at("body").get<std::string>());
    }
}

TEST_CASE("Every shared stop request has the exact authorization refusal or empty 204", "[delivery][api][contract]")
{
    const auto shared = cases();
    for (const auto& entry : shared.at("scanStops")) {
        INFO(entry.at("name").get<std::string>());
        Served served(entry.at("token").get<std::string>(), 1);
        const auto answer = httplib::Client("127.0.0.1", served.port)
            .Delete("/api/v1/scan", httplib::Headers{{"Authorization", entry.at("sent").get<std::string>()}});
        REQUIRE(answer);
        CHECK(answer->status == entry.at("status").get<int>());
        CHECK(answer->body == entry.at("body").get<std::string>());
        CHECK(served.scans.stopped.load() == entry.at("calls").get<unsigned>());
    }
}

TEST_CASE("Every refusal to scan of the shared cases carries its status and its code", "[delivery][api][contract]")
{
    const auto shared = cases();
    REQUIRE(shared.at("scanRefusals").size() >= 4);
    for (const auto& entry : shared.at("scanRefusals")) {
        INFO(entry.at("name").get<std::string>());
        Served served(entry.at("token").get<std::string>(), 1);
        if (!entry.at("refusal").is_null()) {
            const std::string code = entry.at("refusal");
            constexpr std::array refusals{ScanStartError::tuner_busy, ScanStartError::already_running,
                ScanStartError::generation_exhausted, ScanStartError::persistence_refused, ScanStartError::worker_unavailable};
            const auto found = std::ranges::find_if(refusals, [&](ScanStartError refusal) { return code_of(refusal) == code; });
            REQUIRE(found != refusals.end());
            served.scans.refusal = *found;
        }

        const auto answer = httplib::Client("127.0.0.1", served.port)
            .Post("/api/v1/scan", httplib::Headers{{"Authorization", entry.at("sent").get<std::string>()}}, "", "application/json");

        REQUIRE(answer);
        CHECK(answer->status == entry.at("status").get<int>());
        CHECK(answer->body == entry.at("body").get<std::string>());
    }
}

TEST_CASE("Every signal document of the shared cases is written byte for byte", "[delivery][api][contract]")
{
    const auto shared = cases();
    REQUIRE(shared.at("signal").size() >= 3);
    for (const auto& entry : shared.at("signal")) {
        INFO(entry.at("name").get<std::string>());
        const auto& tuners = entry.at("tuners");
        Served served("", tuners.size());
        for (std::size_t index = 0; index < tuners.size(); ++index) {
            if (tuners[index].at("open").get<bool>()) {
                served.signal.publish(index, SignalReading{tuners[index].at("locked"), measure_of(tuners[index].at("strength")),
                    measure_of(tuners[index].at("noiseRatio")), measure_of(tuners[index].at("quality"))});
            }
        }
        CHECK(served.get("/api/v1/signal") == entry.at("body").get<std::string>());
    }
}

TEST_CASE("Every device list and line-up of the shared cases is written byte for byte", "[delivery][api][contract]")
{
    const auto shared = cases();
    Served served("", 1);
    for (const auto& entry : shared.at("devices")) {
        INFO(entry.at("name").get<std::string>());
        served.devices.present.clear();
        for (const auto& device : entry.at("devices")) {
            const auto usb_id = [&device](std::string_view name) -> std::optional<std::uint16_t> {
                if (!device.contains(name) || device.at(name).is_null()) {
                    return std::nullopt;
                }
                return static_cast<std::uint16_t>(std::stoul(device.at(name).get<std::string>(), nullptr, 16));
            };
            served.devices.present.push_back(TunerDevice{device.at("name"), device.at("detail"), device.at("systems").get<std::vector<std::string>>(),
                usb_id("vendorId"), usb_id("productId")});
        }
        CHECK(served.get("/api/v1/devices") == entry.at("body").get<std::string>());
    }
    for (const auto& entry : shared.at("lineup")) {
        INFO(entry.at("name").get<std::string>());
        served.lineup.listed.clear();
        for (const auto& channel : entry.at("channels")) {
            served.lineup.listed.push_back(NumberedService{ScannedService{channel.at("originalNetwork"), channel.at("transportStream"),
                qvn::domain::ServiceId(channel.at("service").get<std::uint16_t>()), std::nullopt, channel.at("name")}, channel.at("number")});
        }
        CHECK(served.get("/api/v1/lineup") == entry.at("body").get<std::string>());
    }
}
