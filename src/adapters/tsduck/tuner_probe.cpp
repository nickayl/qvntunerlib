/// @file tuner_probe.cpp

#include <charconv>
#include <atomic>
#include <chrono>
#include <deque>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>
#include <spdlog/spdlog.h>

#include "adapters/tsduck/tsduck_multiplex_stream.hpp"
#include "adapters/tsduck/tsduck_tuner.hpp"
#include "adapters/tsduck/tsduck_platform.hpp"
#if defined(_WIN32)
#include "adapters/bda/bda_vendor_extensions.hpp"
#endif
#include "application/scan_use_case.hpp"

using namespace qvn;

namespace {

/// @brief Reports probe stream outcomes through the probe logger.
class ProbeStreamDiagnostic final : public application::StreamDiagnostic {
public:
    /// @brief Initializes the probe sink.
    /// @param logger The probe logger with an error handler.
    explicit ProbeStreamDiagnostic(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}
    /// @inheritdoc
    void ended() noexcept override { SPDLOG_LOGGER_DEBUG(logger_, "Probe stream ended."); }
    /// @inheritdoc
    void failed(application::TunerError reason) noexcept override { SPDLOG_LOGGER_WARN(logger_, "Probe stream failed: {}.", application::code_of(reason)); }
private:
    std::shared_ptr<spdlog::logger> logger_;
};

/// @brief Reports probe conditions through its logger.
class ProbeTelemetry final : public application::Telemetry {
public:
    /// @brief Initializes the probe telemetry.
    /// @param logger The probe logger with an error handler.
    explicit ProbeTelemetry(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}
    /// @inheritdoc
    void report(application::TelemetryLevel level, std::string_view site, std::string_view message) override
    {
        switch (level) {
        case application::TelemetryLevel::warning:
            logger_->log(spdlog::level::warn, "{}: {}", site, message);
            return;
        case application::TelemetryLevel::error:
            logger_->log(spdlog::level::err, "{}: {}", site, message);
            return;
        }
        logger_->warn("Unknown telemetry level.");
    }
private:
    std::shared_ptr<spdlog::logger> logger_;
};

/// @brief Reads a multiplex and reports packet synchronization.
/// @param device The device name.
/// @param frequency The carrier frequency.
/// @param seconds The capture duration.
/// @param platform The platform shared with the stream.
/// @param diagnostic The probe diagnostic sink.
/// @param telemetry The probe condition reporter.
/// @return Zero on success, otherwise a failure code.
int stream(const char* device, const domain::Frequency frequency, int seconds, std::shared_ptr<const adapters::TsduckPlatform> platform,
    std::shared_ptr<application::StreamDiagnostic> diagnostic, application::Telemetry& telemetry)
{
    application::PacketFanOut packets(64 * 1024 * 1024);
    const auto reader = packets.subscribe();
    application::GuideStore events(4096, telemetry);
    application::SignalBoard signal(1);
    adapters::TsduckMultiplexStream source(device, std::chrono::seconds(8), packets, events, signal, 0, platform, std::move(diagnostic));
    const domain::TerrestrialMultiplex multiplex(frequency, 8'000'000u, std::nullopt);
    if (const auto started = source.start(multiplex); !started) {
        std::cout << "not started: " << application::code_of(started.error()) << '\n';
        return 1;
    }

    std::uint64_t total = 0;
    std::uint64_t lost_sync = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < until) {
        const auto got = reader->read(std::chrono::milliseconds(500));
        if (!got) {
            if (got.error() != application::StreamEnd::idle) {
                std::cout << "ended: " << application::code_of(got.error()) << '\n';
                break;
            }
            continue;
        }
        for (std::size_t at = 0; at < got->size(); at += 188) {
            lost_sync += (*got)[at] != 0x47 ? 1 : 0;
        }
        total += got->size();
    }
    source.stop();
    std::cout << total << " bytes in " << seconds << " s, " << (total * 8 / static_cast<std::uint64_t>(seconds)) << " bit/s, "
              << lost_sync << " packets without sync, " << (total % 188) << " bytes past a whole packet\n";
    return total > 0 && lost_sync == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[])
{
#if defined(_WIN32)
    adapters::BdaVendorExtensions registry;
    auto owned_platform = adapters::TsduckPlatform::create(registry);
#else
    auto owned_platform = adapters::TsduckPlatform::create();
#endif
    std::shared_ptr<const adapters::TsduckPlatform> platform = std::move(owned_platform);
    const auto logger = spdlog::default_logger();
    const auto log_failures = std::make_shared<std::atomic_uint64_t>(0);
    logger->set_error_handler([log_failures](const std::string&) noexcept { log_failures->fetch_add(1, std::memory_order_relaxed); });
    const auto diagnostic = std::make_shared<ProbeStreamDiagnostic>(logger);
    ProbeTelemetry telemetry(logger);
    if (argc == 5 && std::string_view(argv[1]) == "--stream") {
        std::uint64_t hertz = 0;
        int seconds = 0;
        const std::string_view first(argv[3]);
        const std::string_view second(argv[4]);
        std::from_chars(first.data(), first.data() + first.size(), hertz);
        std::from_chars(second.data(), second.data() + second.size(), seconds);
        const auto frequency = domain::Frequency::from_hertz(hertz);
        if (!frequency || seconds < 1 || seconds > 600) {
            std::cerr << "usage: qvn_tuner_probe --stream <device> <hertz> <seconds 1-600>\n";
            return 2;
        }
        return stream(argv[2], *frequency, seconds, platform, diagnostic, telemetry);
    }

    if (argc < 3) {
        std::cerr << "usage: qvn_tuner_probe <device> <hertz>...\n       qvn_tuner_probe --stream <device> <hertz> <seconds>\n";
        return 2;
    }

    std::deque<domain::TerrestrialMultiplex> owned;
    std::vector<const domain::Multiplex*> carriers;
    for (int index = 2; index < argc; ++index) {
        const std::string_view text(argv[index]);
        std::uint64_t hertz = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), hertz);
        const auto frequency = domain::Frequency::from_hertz(hertz);
        if (parsed.ec != std::errc() || parsed.ptr != text.data() + text.size() || !frequency) {
            std::cerr << "not a broadcast frequency in hertz: " << text << '\n';
            return 2;
        }
        owned.emplace_back(*frequency, 8'000'000u, std::nullopt);
    }
    for (const auto& multiplex : owned) {
        carriers.push_back(&multiplex);
    }

    adapters::TsduckTuner tuner(argv[1], std::chrono::seconds(8), platform);
    const application::ChannelNumbering numbering;
    const application::ScanUseCase scan(numbering, [] { std::this_thread::sleep_for(std::chrono::seconds(4)); });
    const auto report = scan.scan(tuner, carriers, [](const application::ScanProgress& step) {
        std::cout << step.asked << " of " << step.total << " carriers, " << step.services << " services\n";
    });

    for (const auto& given : report.services) {
        const application::ScannedService& service = given.numbered.service;
        std::cout << given.numbered.number << '\t' << service.name << '\t' << service.transport_stream << '/' << service.service.value()
                  << '\t' << given.multiplex.frequency.hertz() << '\n';
    }
    for (const auto& skipped : report.skipped) {
        std::cout << "skipped " << skipped.multiplex.frequency.hertz() << ": " << application::code_of(skipped.reason) << '\n';
    }
    if (!tuner.last_failure().empty()) {
        std::cout << "last failure: " << tuner.last_failure() << '\n';
    }
    return report.interrupted ? 1 : 0;
}
