// Scans the carriers named on the command line and serves the channels found as an HDHomeRun device.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <format>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/spdlog.h>

#include "adapters/tsduck/ts_file_reception.hpp"
#include "adapters/tsduck/ts_file_tuner.hpp"
#include "adapters/tsduck/tsduck_device_inventory.hpp"
#include "adapters/tsduck/tsduck_reception.hpp"
#include "application/lineup_guide.hpp"
#include "application/scan_job.hpp"
#include "delivery/native_api_frontend.hpp"
#include "adapters/tsduck/tsduck_tuner.hpp"
#include "application/lineup_assembler.hpp"
#include "application/tuned_channel_streams.hpp"
#include "delivery/hdhomerun_discovery_responder.hpp"
#include "delivery/hdhomerun_frontend.hpp"
#include "host/host_options.hpp"

namespace {

using namespace qvn;

constexpr std::chrono::seconds lock_wait{8};
constexpr std::chrono::seconds busy_wait{4};
constexpr std::uint32_t terrestrial_bandwidth_hertz = 8'000'000;
constexpr std::size_t viewer_backlog_bytes = 8 * 1024 * 1024;
constexpr std::size_t most_guide_events = 200000;
constexpr std::size_t shortest_token = 16;

volatile std::sig_atomic_t stop_asked = 0;

extern "C" void ask_to_stop(int)
{
    stop_asked = 1;
}

using Carriers = std::vector<std::shared_ptr<const domain::Multiplex>>;

// A recording stands for the tuner when one is named.
std::unique_ptr<application::Tuner> tuner_of(const host::HostOptions& options)
{
    if (!options.emulate.empty()) {
        return std::make_unique<adapters::TsFileTuner>(options.emulate);
    }
    return std::make_unique<adapters::TsduckTuner>(options.device, lock_wait);
}

// Scans once with a tuner of its own, which is closed before any channel is opened.
std::vector<application::Channel> scan(const host::HostOptions& options, const Carriers& carriers, spdlog::logger& log)
{
    std::vector<const domain::Multiplex*> asked;
    for (const auto& carrier : carriers) {
        asked.push_back(carrier.get());
    }

    const std::unique_ptr<application::Tuner> tuner = tuner_of(options);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase use_case(numbering, [] { std::this_thread::sleep_for(busy_wait); });
    const application::ScanReport report = use_case.scan(*tuner, asked, [&log](const application::ScanProgress& step) {
        log.info("Scanned {} of {} carriers, {} services so far.", step.asked, step.total, step.services);
    });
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
    application::ReceptionFactory& reception, const application::GuideStore& events, spdlog::logger& log)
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
        if (!carries || stop_asked != 0) {
            continue;
        }

        application::PacketFanOut unread(viewer_backlog_bytes);
        const auto stream = reception.stream(0, unread);
        if (const auto started = stream->start(*carrier); !started) {
            log.warn("The guide of a carrier was not read: {}.", application::code_of(started.error()));
            continue;
        }
        const auto until = std::chrono::steady_clock::now() + options.guide_listen;
        while (stop_asked == 0 && std::chrono::steady_clock::now() < until) {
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

} // namespace

int main(int argc, char* argv[])
{
    const std::vector<std::string_view> arguments(argv + (argc > 0 ? 1 : 0), argv + argc);
    const auto options = host::HostOptionsReader().read(arguments);
    if (!options) {
        std::cerr << options.error() << '\n' << host::HostOptionsReader::usage;
        return 2;
    }

    const auto log = std::make_shared<spdlog::logger>("qvntuner", std::make_shared<spdlog::sinks::stdout_sink_mt>());
    log->set_level(options->verbose ? spdlog::level::trace : spdlog::level::info);
    log->flush_on(spdlog::level::info);

    Carriers carriers;
    for (const domain::Frequency frequency : options->carriers) {
        carriers.push_back(std::make_shared<domain::TerrestrialMultiplex>(frequency, terrestrial_bandwidth_hertz, std::nullopt));
    }
    std::signal(SIGINT, ask_to_stop);
    std::signal(SIGTERM, ask_to_stop);

    application::Lineup lineup;
    lineup.replace(scan(*options, carriers, *log));
    const std::size_t channels = lineup.services().size();
    if (channels == 0) {
        log->error("The scan found no channel: nothing to serve.");
        return 1;
    }
    log->info("The line-up holds {} channels.", channels);

    application::MultiplexSharing sharing(1);
    application::GuideStore events(most_guide_events);
    application::SignalBoard signal(1);
    std::unique_ptr<application::ReceptionFactory> receptions;
    std::unique_ptr<application::DeviceInventory> inventory;
    if (options->emulate.empty()) {
        receptions = std::make_unique<adapters::TsduckReception>(std::vector<std::string>{options->device}, lock_wait, events, signal);
        inventory = std::make_unique<adapters::TsduckDeviceInventory>();
    } else {
        receptions = std::make_unique<adapters::TsFileReception>(options->emulate, events, signal);
        inventory = std::make_unique<adapters::TsFileInventory>();
    }
    application::ReceptionFactory& reception = *receptions;
    listen_for_guide(*options, lineup, carriers, reception, events, *log);
    const application::LineupGuide guide(lineup, events);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase rescan(numbering, [] { std::this_thread::sleep_for(busy_wait); });
    application::ScanJob scans(rescan, sharing, lineup, carriers, [&options](std::size_t) { return tuner_of(*options); });
    delivery::NativeApiFrontend api(guide, lineup, scans, token_from_environment(*log), signal, *inventory, log);
    if (const auto api_port = api.start(options->listen, options->api_port); !api_port) {
        log->error("The guide could not be served: {}.", delivery::code_of(api_port.error()));
        return 1;
    }
    application::TunedChannelStreams streams(lineup, sharing, reception, viewer_backlog_bytes);
    delivery::HdHomeRunFrontend frontend(
        delivery::DeviceIdentity{std::format("{:08X}", options->device_id), options->name, "", 1}, lineup, streams, log);
    const auto port = frontend.start(options->listen, options->port);
    if (!port) {
        log->error("The device could not be served: {}.", delivery::code_of(port.error()));
        return 1;
    }

    delivery::HdHomeRunDiscoveryResponder discovery(delivery::HdHomeRunDiscovery(options->device_id, 1), *port, log);
    if (options->discovery && !discovery.start("0.0.0.0", delivery::HdHomeRunDiscovery::port)) {
        log->warn("Discovery is off: clients add the device by its address.");
    }

    while (stop_asked == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    log->info("Stopping.");
    return 0;
}