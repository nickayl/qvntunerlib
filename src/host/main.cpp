/// @file Native tuner host composition root.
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
#include <spdlog/sinks/null_sink.h>

#include "application/lineup_guide.hpp"
#include "application/lineup_persistence.hpp"
#include "application/scan_job.hpp"
#include "delivery/native_api_frontend.hpp"
#include "application/lineup_assembler.hpp"
#include "application/tuned_channel_streams.hpp"
#include "delivery/hdhomerun_discovery_responder.hpp"
#include "delivery/hdhomerun_frontend.hpp"
#if defined(QVN_HAS_SATIP_FRONTEND)
#include "delivery/satip_frontend.hpp"
#include "delivery/satip_announcement.hpp"
#include "delivery/satip_description_frontend.hpp"
#endif
#include "delivery/system_recording_lease_ids.hpp"
#include "host/backend_catalogue.hpp"
#include "host/file_lineup_persistence.hpp"
#include "host/host_lifecycles.hpp"
#include "host/logger_telemetry.hpp"
#include "host/log_failure_counter.hpp"
#include "host/repeat_log_sink.hpp"
#include "host/sentry_sink_factory.hpp"
#include "host/host_options.hpp"
#include "host/service_management.hpp"
#include "host/stop_deadline.hpp"

namespace {

using namespace qvn;

constexpr std::chrono::seconds busy_wait{4};
constexpr std::size_t viewer_backlog_bytes = 8 * 1024 * 1024;
constexpr std::size_t most_guide_events = 200000;
constexpr std::size_t shortest_token = 16;

static_assert(std::atomic_bool::is_always_lock_free);
std::atomic_bool stop_asked = false;


using Carriers = std::vector<std::shared_ptr<const domain::Multiplex>>;

struct InitialScanResult {
    std::vector<application::Channel> channels;
    bool interrupted;
};

/// @brief Retains the process logger for the host lifetime.
class DefaultLoggerScope final {
public:
    explicit DefaultLoggerScope(std::shared_ptr<spdlog::logger> logger) : previous_(spdlog::default_logger())
    { spdlog::set_default_logger(std::move(logger)); }
    ~DefaultLoggerScope() { spdlog::set_default_logger(std::move(previous_)); }
private:
    std::shared_ptr<spdlog::logger> previous_;
};

/// @brief Scans the configured carrier groups with a dedicated tuner.
/// @param backend The selected tuner backend.
/// @param groups The carrier alternatives to scan.
/// @param log The host logger.
/// @param lifecycle The host cancellation role.
/// @return The resulting line-up and interruption state.
InitialScanResult scan(const application::TunerBackend& backend, std::vector<application::CarrierAlternatives> groups, spdlog::logger& log,
    const application::HostLifecycle& lifecycle)
{
    const std::unique_ptr<application::Tuner> tuner = backend.tuner(0);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase use_case(numbering, [] { std::this_thread::sleep_for(busy_wait); });
    application::ScanCheckpoint checkpoint;
    const application::ScanReport report = use_case.scan_groups(*tuner, groups, checkpoint, [&log](const application::ScanProgress& step) {
        SPDLOG_LOGGER_INFO(&log, "Scanned {} of {} carriers, {} services so far.", step.asked, step.total, step.services);
    }, [&lifecycle] { return lifecycle.stop_requested(); });
    for (const application::SkippedCarrier& skipped : report.skipped) {
        SPDLOG_LOGGER_WARN(&log, "Carrier {} Hz gave nothing: {}.", skipped.multiplex.frequency.hertz(), application::code_of(skipped.reason));
    }
    if (report.interrupted) {
        SPDLOG_LOGGER_ERROR(&log, "The tuner left during the scan.");
    }
    return {application::LineupAssembler().assemble(report, checkpoint.locked_carriers), report.interrupted};
}

/// @brief Collects initial guide events from the line-up carriers.
/// @param options The effective host configuration.
/// @param lineup The scanned or restored line-up.
/// @param reception The multiplex reception factory.
/// @param events The guide store.
/// @param log The host logger.
/// @param lifecycle The host cancellation role.
void listen_for_guide(const host::HostOptions& options, const application::Lineup& lineup,
    application::ReceptionFactory& reception, const application::GuideStore& events, spdlog::logger& log,
    const application::HostLifecycle& lifecycle)
{
    if (options.guide_listen == std::chrono::seconds::zero()) {
        return;
    }
    Carriers carriers;
    std::set<application::MultiplexKey> seen;
    for (const auto& service : lineup.services()) {
        const auto channel = lineup.channel(service.number);
        if (channel && seen.insert(application::MultiplexKeyReader().read(*channel->carrier)).second) {
            carriers.push_back(channel->carrier);
        }
    }
    for (const auto& carrier : carriers) {
        if (lifecycle.stop_requested()) {
            continue;
        }

        application::PacketFanOut unread(viewer_backlog_bytes);
        const auto stream = reception.stream(0, unread);
        if (const auto started = stream->start(*carrier); !started) {
            SPDLOG_LOGGER_WARN(&log, "The guide of a carrier was not read: {}.", application::code_of(started.error()));
            continue;
        }
        const auto until = std::chrono::steady_clock::now() + options.guide_listen;
        while (!lifecycle.stop_requested() && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        stream->stop();
        SPDLOG_LOGGER_INFO(&log, "The guide holds {} events.", events.size());
    }
}

/// @brief Reads the optional authorization token.
/// @param log The host logger.
/// @return The token, or an empty string if absent or too short.
std::string token_from_environment(spdlog::logger& log)
{
    const char* const value = std::getenv("QVNTUNER_TOKEN");
    const std::string token = value == nullptr ? std::string() : std::string(value);
    if (!token.empty() && token.size() < shortest_token) {
        SPDLOG_LOGGER_WARN(&log, "QVNTUNER_TOKEN is shorter than {} characters and is not used.", shortest_token);
        return {};
    }
    return token;
}

int serve(const host::HostOptions& settings, application::HostLifecycle& lifecycle, bool service = false)
{
    const auto* options = &settings;
    const bool child = options->parent != 0;
    std::vector<spdlog::sink_ptr> sinks{std::make_shared<spdlog::sinks::stderr_sink_mt>()};
    bool data_log_failed = false;
    if (!options->data.empty()) {
        std::error_code error;
        std::filesystem::create_directories(options->data, error);
        if (error) {
            data_log_failed = true;
        } else {
            try {
                const auto path = std::filesystem::path(options->data) / "qvntuner.log";
                sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(path.string(), 5 * 1024 * 1024, 3));
            } catch (const spdlog::spdlog_ex&) {
                data_log_failed = true;
            }
        }
    }
    const char* sentry_dsn = std::getenv("QVNTUNER_SENTRY_DSN");
    const auto external = host::SentrySinkFactory().open(sentry_dsn ? sentry_dsn : "", options->data);
    if (external && *external) { sinks.push_back(*external); }
    const auto capped = std::make_shared<host::RepeatLogSink>(std::move(sinks));
    const auto log = std::make_shared<spdlog::logger>("qvntuner", capped);
    log->set_level(options->verbose ? spdlog::level::trace : spdlog::level::info);
    log->flush_on(spdlog::level::info);
    const auto log_failures = std::make_shared<host::LogFailureCounter<>>();
    log->set_error_handler([log_failures](const std::string&) noexcept { log_failures->record(); });
    const DefaultLoggerScope default_logger(log);
    if (!external) { SPDLOG_LOGGER_WARN(log, "External telemetry unavailable."); }
    if (data_log_failed) {
        SPDLOG_LOGGER_WARN(log, "Data log unavailable; continuing on stderr.");
    }
    const std::string token = token_from_environment(*log);
    if (child && token.empty()) {
        SPDLOG_LOGGER_ERROR(log, "Child mode requires QVNTUNER_TOKEN.");
        return 2;
    }

    host::BackendCatalogue catalogue;
    const auto composed = host::BuiltInBackends().add_to(catalogue);
    if (!composed) {
        SPDLOG_LOGGER_ERROR(log, "{}", composed.error());
        return 1;
    }
    if (!*composed) {
        SPDLOG_LOGGER_INFO(log, "This build holds no multiplex decoder.");
    }
    const auto made = catalogue.make(options->backend, application::BackendRequest{options->device, options->lock_wait});
    if (!made) {
        SPDLOG_LOGGER_ERROR(log, "{}", made.error());
        return 2;
    }
    const application::TunerBackend& backend = **made;

    std::unique_ptr<application::LineupPersistence> persistence;
    if (options->data.empty()) {
        persistence = std::make_unique<application::DisabledLineupPersistence>();
    } else {
        persistence = std::make_unique<host::FileLineupPersistence>(options->data, log);
    }
    application::Lineup lineup;
    lineup.replace_restored(persistence->load());
    host::LoggerTelemetry telemetry(log);
    std::optional<application::ScanStartError> initial_refusal;
    if (!service && !child) {
        const auto generation = persistence->begin_scan(lineup.snapshot());
        if (!generation) {
            initial_refusal = application::scan_start_error(generation.error());
            SPDLOG_LOGGER_WARN(log, "The initial scan was refused: {}.", application::code_of(*initial_refusal));
        } else {
            auto result = scan(backend, options->carrier_plan->groups(), *log, lifecycle);
            if (!lifecycle.stop_requested() && !result.channels.empty()) {
                if (!result.interrupted) {
                    if (const auto stored = persistence->save(result.channels); !stored) {
                        telemetry.report(application::TelemetryLevel::warning, "scan.persistence", stored.error());
                    }
                    lineup.replace(std::move(result.channels));
                } else if (lineup.origin() == application::LineupOrigin::empty) {
                    lineup.replace(std::move(result.channels));
                }
            }
        }
    }
    if (lifecycle.stop_requested()) {
        return 0;
    }
    const std::size_t channels = lineup.services().size();
    if (channels == 0 && !service && !child) {
        SPDLOG_LOGGER_ERROR(log, "The scan found no channel: nothing to serve.");
        return 1;
    }
    SPDLOG_LOGGER_INFO(log, "The line-up holds {} channels.", channels);

    application::MultiplexSharing sharing(backend.tuners(), options->lock_wait);
    application::GuideStore events(most_guide_events, telemetry);
    application::SignalBoard signal(backend.tuners());
    const std::unique_ptr<application::ReceptionFactory> receptions = backend.reception(events, signal);
    const std::unique_ptr<application::DeviceInventory> inventory = backend.inventory();
    application::ReceptionFactory& reception = *receptions;
    if (!child && !service) {
        listen_for_guide(*options, lineup, reception, events, *log, lifecycle);
    }
    if (lifecycle.stop_requested()) {
        return 0;
    }
    const application::LineupGuide guide(lineup, events);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase rescan(numbering, [] { std::this_thread::sleep_for(busy_wait); });
    application::ScanJob scans(rescan, sharing, lineup, *persistence, telemetry, options->carrier_plan->groups(), [&backend](std::size_t tuner) { return backend.tuner(tuner); }, std::chrono::steady_clock::now, initial_refusal);
    delivery::SystemRecordingLeaseIds ids;
    application::TunedChannelStreams streams(lineup, sharing, reception, ids, viewer_backlog_bytes);
    delivery::NativeApiFrontend api(guide, lineup, scans, streams, token, signal, *inventory, log,
        delivery::NativeApiFrontend::default_signal_pace, [log_failures]() noexcept { return log_failures->value(); });
    const auto api_port = api.start(options->listen, options->api_port);
    if (!api_port) {
        SPDLOG_LOGGER_ERROR(log, "The guide could not be served: {}.", delivery::code_of(api_port.error()));
        return 1;
    }
#if defined(QVN_HAS_SATIP_FRONTEND)
    delivery::SatIpFrontend satip(streams, signal, log);
    std::optional<delivery::SatIpDeviceDescription> satip_description;
    std::unique_ptr<delivery::SatIpDescriptionFrontend> satip_http;
    std::optional<std::uint16_t> satip_http_port;
    if (options->satip) {
        const auto rtsp_port = satip.start(options->listen, options->satip_port);
        if (!rtsp_port) {
            SPDLOG_LOGGER_ERROR(log, "The SAT>IP frontend could not be served: {}.", delivery::code_of(rtsp_port.error()));
            return 1;
        }
        satip_description = delivery::SatIpDeviceDescription::make(options->device_id, *rtsp_port, *options->carrier_plan, backend.tuners());
        if (!satip_description) {
            SPDLOG_LOGGER_ERROR(log, "The SAT>IP frontend has no supported carrier plan.");
            return 2;
        }
        satip_http = std::make_unique<delivery::SatIpDescriptionFrontend>(*satip_description, log);
        const auto description_port = satip_http->start(options->listen, options->satip_description_port);
        if (!description_port) {
            SPDLOG_LOGGER_ERROR(log, "The SAT>IP description could not be served: {}.", delivery::code_of(description_port.error()));
            return 1;
        }
        satip_http_port = *description_port;
    }
#else
    if (options->satip) {
        SPDLOG_LOGGER_ERROR(log, "This build does not contain the SAT>IP frontend.");
        return 2;
    }
#endif
    delivery::HdHomeRunFrontend frontend(
        delivery::DeviceIdentity{std::format("{:08X}", options->device_id), options->name, "", backend.tuners()}, lineup, streams, streams, log);
    const auto port = frontend.start(options->listen, options->port);
    if (!port) {
        SPDLOG_LOGGER_ERROR(log, "The device could not be served: {}.", delivery::code_of(port.error()));
        return 1;
    }

    delivery::HdHomeRunDiscoveryResponder discovery(delivery::HdHomeRunDiscovery(options->device_id, static_cast<std::uint8_t>(backend.tuners())), *port, log);
    if (options->discovery && !discovery.start("0.0.0.0", delivery::HdHomeRunDiscovery::port)) {
        SPDLOG_LOGGER_WARN(log, "Discovery is off: clients add the device by its address.");
    }

#if defined(QVN_HAS_SATIP_FRONTEND)
    std::optional<delivery::SatIpAnnouncement> satip_announcement;
    if (satip_description && satip_http_port && options->discovery) {
        satip_announcement.emplace(*satip_description, options->listen, *satip_http_port);
        if (!satip_announcement->started()) {
            SPDLOG_LOGGER_WARN(log, "SAT>IP discovery is off: clients add the device by its address.");
        }
    }
#endif
    lifecycle.ready(application::ReadyNotice{delivery::NativeApiFrontend::version, *port, *api_port});
    if (service && !lifecycle.stop_requested()) {
        if (const auto started = scans.start(); !started) {
            SPDLOG_LOGGER_WARN(log, "The service could not start its initial scan: {}.", application::code_of(started.error()));
        }
    }
    while (!lifecycle.stop_requested()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    SPDLOG_LOGGER_INFO(log, "Stopping.");
    return 0;
}

} // namespace

int main(int argc, char* argv[])
{
    const std::vector<std::string_view> arguments(argv + (argc > 0 ? 1 : 0), argv + argc);
    if (arguments.size() == 1 && arguments.front() == "--version") {
        std::cout << "qvntuner " << delivery::NativeApiFrontend::product_version << '\n';
        return 0;
    }
    if (arguments.size() == 1 && arguments.front() == "--build-info") {
        std::cout << std::format(R"({{"version":"{}","sourceCommit":"{}"}})", delivery::NativeApiFrontend::product_version, QVN_SOURCE_COMMIT) << '\n';
        return 0;
    }
    if (arguments.size() == 1 && arguments.front() == "--check-runtime") {
        const auto quiet = std::make_shared<spdlog::logger>("runtime-probe", std::make_shared<spdlog::sinks::null_sink_mt>());
        const DefaultLoggerScope default_logger(quiet);
        if (const auto runtime = host::BuiltInBackends().verify_runtime(); !runtime) {
            std::cerr << runtime.error() << '\n';
            return 2;
        }
        std::cout << "runtime ready\n";
        return 0;
    }
    const auto command = host::ServiceCommandReader().read(arguments);
    if (!command) {
        std::cerr << command.error() << '\n';
        return 2;
    }
    const host::PlatformService platform_service;
    if (command->action == host::ServiceAction::remove) {
        const auto removed = platform_service.remove(command->user);
        if (!removed) {
            std::cerr << removed.error() << '\n';
            return 2;
        }
        return 0;
    }
    if (command->action == host::ServiceAction::install) {
        const auto filename = command->configuration.string();
        const std::vector<std::string_view> config_arguments{"--config", filename};
        const auto configured = host::HostOptionsReader().read_with_file(config_arguments);
        if (!configured || configured->parent != 0) {
            std::cerr << (configured ? "service configuration must not name a child parent" : configured.error()) << '\n';
            return 2;
        }
        if (!command->data.empty() && std::filesystem::path(configured->data).lexically_normal() != command->data.lexically_normal()) {
            std::cerr << "--data must match data= in the service configuration\n";
            return 2;
        }
#if defined(__linux__)
        if (!command->user && std::filesystem::path(configured->data).lexically_normal() != "/var/lib/qvntuner") {
            std::cerr << "systemd system service requires data=/var/lib/qvntuner; use --user for other folders\n";
            return 2;
        }
#endif
        const auto executable = platform_service.executable_path();
        if (!executable) {
            std::cerr << executable.error() << '\n';
            return 2;
        }
        const auto definition = host::ServiceDefinition::make(*executable, command->configuration);
        if (!definition) {
            std::cerr << definition.error() << '\n';
            return 2;
        }
        const auto installed = platform_service.install(*definition, command->user);
        if (!installed) {
            std::cerr << installed.error() << '\n';
            return 2;
        }
        return 0;
    }
    const auto options = host::HostOptionsReader().read_with_file(command->host_arguments);
    if (!options) {
        std::cerr << options.error() << '\n' << host::HostOptionsReader::usage;
        return 2;
    }
    host::install_stop_handlers(stop_asked);
    if (command->action == host::ServiceAction::run) {
        if (options->parent != 0) {
            std::cerr << "--service and --child are mutually exclusive\n";
            return 2;
        }
        const auto outcome = platform_service.run(stop_asked, [&options](application::HostLifecycle& lifecycle) {
            return serve(*options, lifecycle, true);
        });
        if (!outcome) {
            std::cerr << outcome.error() << '\n';
            return 2;
        }
        return *outcome;
    }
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
    const host::StopDeadline watchdog([&child] { return (**child).parent_gone(); }, [] { std::_Exit(3); });
    const int outcome = serve(*options, **child);
    return (**child).parent_gone() ? 3 : outcome;
}
