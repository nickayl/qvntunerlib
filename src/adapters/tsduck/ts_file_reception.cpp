#include "adapters/tsduck/ts_file_reception.hpp"

#include <fstream>
#include <map>
#include <utility>
#include <vector>

#include "adapters/tsduck/ts_file_tuner.hpp"
#include "adapters/tsduck/tsduck_event_reader.hpp"
#include "adapters/tsduck/tsduck_service_filter.hpp"
#include "tsTSPacket.h"

namespace qvn::adapters {

namespace {

constexpr std::size_t packets_per_read = 512;
// A program clock counts 27 million ticks a second.
constexpr std::uint64_t clock_rate = 27'000'000;
constexpr std::size_t pace_sample = 20'000;

} // namespace

TsFileMultiplexStream::TsFileMultiplexStream(std::filesystem::path recording, application::PacketFanOut& packets,
    application::GuideStore& events, application::SignalBoard& signal, std::size_t tuner,
    std::shared_ptr<application::StreamDiagnostic> diagnostic)
    : TsFileMultiplexStream(std::move(recording), stream_output(packets, events, signal, tuner, std::move(diagnostic)))
{
}

TsFileMultiplexStream::TsFileMultiplexStream(std::filesystem::path recording, StreamOutput output)
    : recording_(std::move(recording)), output_(std::move(output))
{
}

TsFileMultiplexStream::~TsFileMultiplexStream()
{
    stop();
}

std::uint64_t TsFileMultiplexStream::pace_of(std::span<const std::uint8_t> packets)
{
    std::map<ts::PID, std::pair<std::uint64_t, std::size_t>> first;
    for (std::size_t at = 0; at + ts::PKT_SIZE <= packets.size(); at += ts::PKT_SIZE) {
        ts::TSPacket packet;
        std::copy_n(packets.begin() + static_cast<std::ptrdiff_t>(at), ts::PKT_SIZE, packet.b);
        if (!packet.hasValidSync() || !packet.hasPCR()) {
            continue;
        }
        const std::uint64_t clock = packet.getPCR();
        const auto [seen, added] = first.try_emplace(packet.getPID(), clock, at);
        if (!added && clock > seen->second.first) {
            const std::uint64_t bits = (at - seen->second.second) * 8;
            const std::uint64_t pace = bits * clock_rate / (clock - seen->second.first);
            return pace == 0 ? fallback_bits_per_second : pace;
        }
    }
    return fallback_bits_per_second;
}

std::expected<void, application::TunerError> TsFileMultiplexStream::start(const domain::Multiplex& multiplex)
{
    stop();
    if (const auto locked = TsFileTuner(recording_).tune(multiplex); !locked) {
        return locked;
    }

    replaying_ = std::jthread([this](std::stop_token stop) {
        bool failed = false;
        try {
            std::ifstream file(recording_, std::ios::binary);
            std::vector<std::uint8_t> buffer(pace_sample * ts::PKT_SIZE);
            file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const std::uint64_t pace = pace_of({buffer.data(), static_cast<std::size_t>(file.gcount())});
            file.clear();
            file.seekg(0);
            buffer.resize(packets_per_read * ts::PKT_SIZE);

            TsduckEventReader guide(output_.event);
            output_.signal(application::SignalReading{true, std::nullopt, std::nullopt});
            auto due = std::chrono::steady_clock::now();
            while (!stop.stop_requested()) {
                file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
                const std::size_t whole = static_cast<std::size_t>(file.gcount()) / ts::PKT_SIZE * ts::PKT_SIZE;
                if (whole == 0) {
                    // The end of the recording: it begins again.
                    file.clear();
                    if (!file.seekg(0) || file.peek() == std::ifstream::traits_type::eof()) {
                        break;
                    }
                    continue;
                }

                const std::span<const std::uint8_t> read(buffer.data(), whole);
                guide.read(read);
                output_.packets(read);
                due += std::chrono::microseconds(whole * 8 * 1'000'000 / pace);
                std::this_thread::sleep_until(due);
            }
        } catch (...) { failed = true; }
        try { output_.end(); } catch (...) { failed = true; }
        if (output_.diagnostic) {
            if (failed || !stop.stop_requested()) { output_.diagnostic->failed(application::TunerError::failed); }
            else { output_.diagnostic->ended(); }
        }
    });
    return {};
}

void TsFileMultiplexStream::stop()
{
    if (replaying_.joinable()) {
        replaying_.request_stop();
        replaying_.join();
    }
}

TsFileReception::TsFileReception(std::filesystem::path recording, application::GuideStore& events, application::SignalBoard& signal,
    std::shared_ptr<application::StreamDiagnostic> diagnostic)
    : recording_(std::move(recording)), events_(events), signal_(signal), diagnostic_(std::move(diagnostic))
{
}

std::unique_ptr<application::MultiplexStream> TsFileReception::stream(std::size_t tuner, application::PacketFanOut& packets)
{
    return std::make_unique<TsFileMultiplexStream>(recording_, packets, events_, signal_, tuner, diagnostic_);
}

std::unique_ptr<application::ServiceFilter> TsFileReception::filter(domain::ServiceId service)
{
    return std::make_unique<TsduckServiceFilter>(service);
}

} // namespace qvn::adapters
