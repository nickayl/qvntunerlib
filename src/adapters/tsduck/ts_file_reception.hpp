#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <thread>

#include "adapters/tsduck/stream_output.hpp"
#include "application/device_inventory.hpp"
#include "application/guide_store.hpp"
#include "application/reception.hpp"
#include "application/signal_board.hpp"

namespace qvn::adapters {

/// @brief Replays a recorded transport stream at its own pace, over and over, as a tuner would deliver it.
class TsFileMultiplexStream final : public application::MultiplexStream {
public:
    /// @brief The pace of a recording that carries no clock to tell its own by.
    static constexpr std::uint64_t fallback_bits_per_second = 20'000'000;

    /// @brief Initializes a stream over a file.
    /// @param recording The transport stream of one multiplex.
    /// @param packets The fan-out the packets are published to; it outlives this object.
    /// @param events The store the events the recording announces are kept in; it outlives this object.
    /// @param signal The board the tuner is shown as locked on; it outlives this object.
    /// @param tuner The index the board knows this tuner by.
    TsFileMultiplexStream(std::filesystem::path recording, application::PacketFanOut& packets, application::GuideStore& events,
        application::SignalBoard& signal, std::size_t tuner, std::shared_ptr<application::StreamDiagnostic> diagnostic = {});

    /// @brief Makes a replay with callbacks that receive its output.
    TsFileMultiplexStream(std::filesystem::path recording, StreamOutput output);

    ~TsFileMultiplexStream() override;

    /// @brief Starts replaying.
    /// @param multiplex Ignored: a recording holds one multiplex.
    /// @return Nothing once the replay runs, or why the recording cannot be locked.
    [[nodiscard]] std::expected<void, application::TunerError> start(const domain::Multiplex& multiplex) override;

    /// @brief Stops replaying and waits for the replay to end.
    void stop() override;

    /// @brief Gets the pace of a stretch of packets from the first two clock references of one PID.
    /// @param packets Whole 188-byte packets from the start of a recording.
    /// @return The bits per second, or <see cref="fallback_bits_per_second"/> when no two references tell it.
    [[nodiscard]] static std::uint64_t pace_of(std::span<const std::uint8_t> packets);

private:
    std::filesystem::path recording_;
    StreamOutput output_;
    std::jthread replaying_;
};

/// @brief Makes the receptions of tuners that replay one recording.
class TsFileReception final : public application::ReceptionFactory {
public:
    /// @brief Initializes the factory.
    /// @param recording The transport stream of one multiplex.
    /// @param events The store the events are kept in; it outlives this object.
    /// @param signal The board of the tuners; it outlives this object.
    TsFileReception(std::filesystem::path recording, application::GuideStore& events, application::SignalBoard& signal,
        std::shared_ptr<application::StreamDiagnostic> diagnostic = {});

    [[nodiscard]] std::unique_ptr<application::MultiplexStream> stream(std::size_t tuner, application::PacketFanOut& packets) override;

    [[nodiscard]] std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId service) override;

private:
    std::filesystem::path recording_;
    application::GuideStore& events_;
    application::SignalBoard& signal_;
    std::shared_ptr<application::StreamDiagnostic> diagnostic_;
};

/// @brief Lists the one tuner a recording stands for.
class TsFileInventory final : public application::DeviceInventory {
public:
    [[nodiscard]] std::expected<std::vector<application::TunerDevice>, application::TunerError> list() const override
    {
        return std::vector<application::TunerDevice>{{"Emulated tuner", "recording", {}}};
    }
};

} // namespace qvn::adapters
