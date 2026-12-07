// Scans the carriers named on the command line and serves the channels found as an HDHomeRun device.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <format>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/spdlog.h>

#include "application/lineup_guide.hpp"
#include "application/scan_job.hpp"
#include "delivery/native_api_frontend.hpp"
#include "application/lineup_assembler.hpp"
#include "application/tuned_channel_streams.hpp"
#include "delivery/hdhomerun_discovery_responder.hpp"
#include "delivery/hdhomerun_frontend.hpp"
#include "host/backend_catalogue.hpp"
#include "host/host_lifecycles.hpp"
#include "host/host_options.hpp"

namespace {

using namespace qvn;

constexpr std::chrono::seconds lock_wait{8};
constexpr std::chrono::seconds busy_wait{4};
constexpr std::uint32_t terrestrial_bandwidth_hertz = 8'000'000;
constexpr std::size_t viewer_backlog_bytes = 8 * 1024 * 1024;
constexpr std::size_t most_guide_events = 200000;
constexpr std::size_t shortest_token = 16;

static_assert(std::atomic_bool::is_always_lock_free);
std::atomic_bool stop_asked = false;

extern "C" void ask_to_stop(int)
{
    stop_asked.store(true, std::memory_order_relaxed);
}

using Carriers = std::vector<std::shared_ptr<const domain::Multiplex>>;

// Scans once with a tuner of its own, which is closed before any channel is opened.
std::vector<application::Channel> scan(const application::TunerBackend& backend, const Carriers& carriers, spdlog::logger& log,
    const application::HostLifecycle& lifecycle)
{
    std::vector<const domain::Multiplex*> asked;
    for (const auto& carrier : carriers) {
        asked.push_back(carrier.get());
    }

    const std::unique_ptr<application::Tuner> tuner = backend.tuner(0);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase use_case(numbering, [] { std::this_thread::sleep_for(busy_wait); });
    const application::ScanReport report = use_case.scan(*tuner, asked, [&log](const application::ScanProgress& step) {
        log.info("Scanned {} of {} carriers, {} services so far.", step.asked, step.total, step.services);
    }, [&lifecycle] { return lifecycle.stop_requested(); });
    for (const application::SkippedCarrier& skipped : report.skipped) {
        log.warn("Carrier {} Hz gave nothing: {}.", skipped.multiplex.frequency.hertz(), application::code_of(skipped.reason));
    }
    if (report.interrupted) {
        log.error("The tuner left during the scan.");
    }
    return application::LineupAssembler().assemble(report, carriers);
}

// Listens to each carrier a channel came from, so the first guide asked is not empty.
void listen_for_guide(const host::HostOptions& options, const application::Lineup& lineup, const Carriers& carriers,
    application::ReceptionFactory& reception, const application::GuideStore& events, spdlog::logger& log,
    const application::HostLifecycle& lifecycle)
{
    if (options.guide_listen == std::chrono::seconds::zero()) {
        return;
    }
    const auto services = lineup.services();
    for (const auto& carrier : carriers) {
        const bool carries = std::ranges::any_of(services, [&](const application::NumberedService& listed) {
            const auto channel = lineup.channel(listed.number);
            return channel && channel->carrier == carrier;
        });
        if (!carries || lifecycle.stop_requested()) {
            continue;
        }

        application::PacketFanOut unread(viewer_backlog_bytes);
        const auto stream = reception.stream(0, unread);
        if (const auto started = stream->start(*carrier); !started) {
            log.warn("The guide of a carrier was not read: {}.", application::code_of(started.error()));
            continue;
        }
        const auto until = std::chrono::steady_clock::now() + options.guide_listen;
        while (!lifecycle.stop_requested() && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        stream->stop();
        log.info("The guide holds {} events.", events.size());
    }
}

// The secret that lets a request start a scan; too short a one is not used.
std::string token_from_environment(spdlog::logger& log)
{
    const char* const value = std::getenv("QVNTUNER_TOKEN");
    const std::string token = value == nullptr ? std::string() : std::string(value);
    if (!token.empty() && token.size() < shortest_token) {
        log.warn("QVNTUNER_TOKEN is shorter than {} characters and is not used.", shortest_token);
        return {};
    }
    return token;
}

int serve(const host::HostOptions& settings, application::HostLifecycle& lifecycle)
{
    const auto* options = &settings;
    const bool child = options->parent != 0;
    std::vector<spdlog::sink_ptr> sinks{std::make_shared<spdlog::sinks::stderr_sink_mt>()};
    if (!options->data.empty()) {
        std::error_code error;
        std::filesystem::create_directories(options->data, error);
        if (error) {
            std::cerr << "--data cannot create log directory: " << error.message() << '\n';
            return 2;
        }
        try {
            const auto path = std::filesystem::path(options->data) / "qvntuner.log";
            sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(path.string(), 5 * 1024 * 1024, 3));
        } catch (const spdlog::spdlog_ex&) {
            std::cerr << "--data cannot open log file\n";
            return 2;
        }
    }
    const auto log = std::make_shared<spdlog::logger>("qvntuner", sinks.begin(), sinks.end());
    log->set_level(options->verbose ? spdlog::level::trace : spdlog::level::info);
    log->flush_on(spdlog::level::info);
    const std::string token = token_from_environment(*log);
    if (child && token.empty()) {
        log->error("Child mode requires QVNTUNER_TOKEN.");
        return 2;
    }

    Carriers carriers;
    for (const domain::Frequency frequency : options->carriers) {
        carriers.push_back(std::make_shared<domain::TerrestrialMultiplex>(frequency, terrestrial_bandwidth_hertz, std::nullopt));
    }
    host::BackendCatalogue catalogue;
    host::BuiltInBackends().add_to(catalogue);
    const auto made = catalogue.make(options->backend, application::BackendRequest{options->device, lock_wait});
    if (!made) {
        log->error("{}", made.error());
        return 2;
    }
    const application::TunerBackend& backend = **made;

    application::Lineup lineup;
    if (!child || !options->emulate.empty()) {
        lineup.replace(scan(backend, carriers, *log, lifecycle));
    }
    if (lifecycle.stop_requested()) {
        return 0;
    }
    const std::size_t channels = lineup.services().size();
    if (channels == 0 && (!child || !options->emulate.empty())) {
        log->error("The scan found no channel: nothing to serve.");
        return 1;
    }
    log->info("The line-up holds {} channels.", channels);

    application::MultiplexSharing sharing(backend.tuners());
    application::GuideStore events(most_guide_events);
    application::SignalBoard signal(backend.tuners());
    const std::unique_ptr<application::ReceptionFactory> receptions = backend.reception(events, signal);
    const std::unique_ptr<application::DeviceInventory> inventory = backend.inventory();
    application::ReceptionFactory& reception = *receptions;
    if (!child) {
        listen_for_guide(*options, lineup, carriers, reception, events, *log, lifecycle);
    }
    if (lifecycle.stop_requested()) {
        return 0;
    }
    const application::LineupGuide guide(lineup, events);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase rescan(numbering, [] { std::this_thread::sleep_for(busy_wait); });
    application::ScanJob scans(rescan, sharing, lineup, carriers, [&backend](std::size_t tuner) { return backend.tuner(tuner); });
    delivery::NativeApiFrontend api(guide, lineup, scans, token, signal, *inventory, log);
    const auto api_port = api.start(options->listen, options->api_port);
    if (!api_port) {
        log->error("The guide could not be served: {}.", delivery::code_of(api_port.error()));
        return 1;
    }
    application::TunedChannelStreams streams(lineup, sharing, reception, viewer_backlog_bytes);
    delivery::HdHomeRunFrontend frontend(
        delivery::DeviceIdentity{std::format("{:08X}", options->device_id), options->name, "", backend.tuners()}, lineup, streams, log);
    const auto port = frontend.start(options->listen, options->port);
    if (!port) {
        log->error("The device could not be served: {}.", delivery::code_of(port.error()));
        return 1;
    }

    delivery::HdHomeRunDiscoveryResponder discovery(delivery::HdHomeRunDiscovery(options->device_id, static_cast<std::uint8_t>(backend.tuners())), *port, log);
    if (options->discovery && !discovery.start("0.0.0.0", delivery::HdHomeRunDiscovery::port)) {
        log->warn("Discovery is off: clients add the device by its address.");
    }

    lifecycle.ready(application::ReadyNotice{delivery::NativeApiFrontend::version, *port, *api_port});
    while (!lifecycle.stop_requested()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    log->info("Stopping.");
    return 0;
}

} // namespace

int main(int argc, char* argv[])
{
    const std::vector<std::string_view> arguments(argv + (argc > 0 ? 1 : 0), argv + argc);
    const auto options = host::HostOptionsReader().read_with_file(arguments);
    if (!options) {
        std::cerr << options.error() << '\n' << host::HostOptionsReader::usage;
        return 2;
    }
    std::signal(SIGINT, ask_to_stop);
    std::signal(SIGTERM, ask_to_stop);
#ifdef SIGBREAK
    std::signal(SIGBREAK, ask_to_stop);
#endif
    if (options->parent == 0) {
        host::ConsoleLifecycle lifecycle(stop_asked);
        return serve(*options, lifecycle);
    }
    auto child = host::ChildLifecycle::watch(options->parent, stop_asked, std::cout);
    if (!child) {
        std::cerr << child.error() << '\n';
        return 3;
    }
    // A stuck driver must not leave an orphan process.
    const std::jthread watchdog([&child](std::stop_token stop) {
        while (!stop.stop_requested() && !(**child).parent_gone()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(4500);
        while (!stop.stop_requested()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::_Exit(3);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    });
    const int outcome = serve(*options, **child);
    return (**child).parent_gone() ? 3 : outcome;
}
