// Scans the carriers named on the command line and serves the channels found as an HDHomeRun device.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <format>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/spdlog.h>

#include "adapters/tsduck/tsduck_reception.hpp"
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

volatile std::sig_atomic_t stop_asked = 0;

extern "C" void ask_to_stop(int)
{
    stop_asked = 1;
}

// Scans once with a tuner of its own, which is closed before any channel is opened.
std::vector<application::Channel> scan(const host::HostOptions& options, spdlog::logger& log)
{
    std::vector<std::shared_ptr<const domain::Multiplex>> carriers;
    std::vector<const domain::Multiplex*> asked;
    for (const domain::Frequency frequency : options.carriers) {
        carriers.push_back(std::make_shared<domain::TerrestrialMultiplex>(frequency, terrestrial_bandwidth_hertz, std::nullopt));
        asked.push_back(carriers.back().get());
    }

    adapters::TsduckTuner tuner(options.device, lock_wait);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase use_case(numbering, [] { std::this_thread::sleep_for(busy_wait); });
    const application::ScanReport report = use_case.scan(tuner, asked, [&log](const application::ScanProgress& step) {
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

    application::Lineup lineup;
    lineup.replace(scan(*options, *log));
    const std::size_t channels = lineup.services().size();
    if (channels == 0) {
        log->error("The scan found no channel: nothing to serve.");
        return 1;
    }
    log->info("The line-up holds {} channels.", channels);

    application::MultiplexSharing sharing(1);
    adapters::TsduckReception reception({options->device}, lock_wait);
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

    std::signal(SIGINT, ask_to_stop);
    std::signal(SIGTERM, ask_to_stop);
    while (stop_asked == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    log->info("Stopping.");
    return 0;
}