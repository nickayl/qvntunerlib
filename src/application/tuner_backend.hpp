#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

#include "application/device_inventory.hpp"
#include "application/guide_store.hpp"
#include "application/multiplex_decoding.hpp"
#include "application/reception.hpp"
#include "application/signal_board.hpp"
#include "application/stream_diagnostic.hpp"
#include "application/tuner.hpp"

namespace qvn::application {

/// @brief Holds what a way of receiving is told when it is made.
struct BackendRequest {
    /// @brief The tuner, the recording or the address the backend receives from, in the terms of that backend.
    std::string source;
    /// @brief The longest wait for a tuner to lock.
    std::chrono::milliseconds lock_wait{8000};
    /// @brief Decodes the tables of packets the backend receives undecoded; none when the build holds no decoder.
    std::shared_ptr<const MultiplexDecoding> decoding{};
    /// @brief Receives stream outcomes when the host supplies a diagnostic sink.
    std::shared_ptr<StreamDiagnostic> stream_diagnostic{};
};

/// @brief Represents one way of receiving multiplexes: the tuners it has and what reads from them.
class TunerBackend {
public:
    virtual ~TunerBackend() = default;
    TunerBackend(const TunerBackend&) = delete;
    TunerBackend& operator=(const TunerBackend&) = delete;

    /// @brief Gets the number of tuners the backend receives with.
    /// @return The number of tuners, at least one.
    [[nodiscard]] virtual std::size_t tuners() const = 0;

    /// @brief Makes the tuner a scan reads through; the caller closes it before a reception opens the same tuner.
    /// @param index The zero-based index of the tuner.
    /// @return The tuner.
    [[nodiscard]] virtual std::unique_ptr<Tuner> tuner(std::size_t index) const = 0;

    /// @brief Makes what streams and filters the multiplexes of the backend's tuners.
    /// @param events The store the events received are kept in; it outlives the factory.
    /// @param signal The board the tuners read their signal onto; it outlives the factory.
    /// @return The factory.
    [[nodiscard]] virtual std::unique_ptr<ReceptionFactory> reception(GuideStore& events, SignalBoard& signal) const = 0;

    /// @brief Makes what lists the tuners of the backend.
    /// @return The inventory.
    [[nodiscard]] virtual std::unique_ptr<DeviceInventory> inventory() const = 0;

protected:
    TunerBackend() = default;
};

} // namespace qvn::application
