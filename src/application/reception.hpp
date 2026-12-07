#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <vector>

#include "application/packet_fan_out.hpp"
#include "application/tuner.hpp"
#include "domain/service_id.hpp"

namespace qvn::application {

/// @brief Reads a whole multiplex from one tuner and publishes its packets.
class MultiplexStream {
public:
    /// @brief Stops reading.
    virtual ~MultiplexStream() = default;
    MultiplexStream(const MultiplexStream&) = delete;
    MultiplexStream& operator=(const MultiplexStream&) = delete;

    /// @brief Locks the tuner to a multiplex and starts publishing its packets.
    /// @param multiplex The multiplex to read; it must outlive the call alone.
    /// @return Nothing once the tuner is locked, or why it did not lock.
    [[nodiscard]] virtual std::expected<void, TunerError> start(const domain::Multiplex& multiplex) = 0;

    /// @brief Stops reading; the readers see the source ending. Does nothing when not started.
    virtual void stop() = 0;

protected:
    MultiplexStream() = default;
};

/// @brief Cuts one service out of the packets of its multiplex.
class ServiceFilter {
public:
    virtual ~ServiceFilter() = default;
    ServiceFilter(const ServiceFilter&) = delete;
    ServiceFilter& operator=(const ServiceFilter&) = delete;

    /// @brief Reads packets of the multiplex and appends those of the service.
    /// @param packets Whole packets of 188 bytes.
    /// @param kept Where the packets of the service are appended.
    virtual void filter(std::span<const std::uint8_t> packets, std::vector<std::uint8_t>& kept) = 0;

protected:
    ServiceFilter() = default;
};

/// @brief Makes what receiving a channel needs: the stream of a tuner and the filter of a service.
class ReceptionFactory {
public:
    virtual ~ReceptionFactory() = default;

    /// @brief Makes the stream of one tuner; nothing is opened until it starts.
    /// @param tuner The zero-based index of the tuner.
    /// @param packets Where the packets are published; it outlives the stream.
    /// @return The stream.
    [[nodiscard]] virtual std::unique_ptr<MultiplexStream> stream(std::size_t tuner, PacketFanOut& packets) = 0;

    /// @brief Makes the filter of one service.
    /// @param service The service to keep.
    /// @return The filter.
    [[nodiscard]] virtual std::unique_ptr<ServiceFilter> filter(domain::ServiceId service) = 0;

protected:
    ReceptionFactory() = default;
    ReceptionFactory(const ReceptionFactory&) = default;
    ReceptionFactory& operator=(const ReceptionFactory&) = default;
};

} // namespace qvn::application