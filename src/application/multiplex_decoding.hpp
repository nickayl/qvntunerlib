#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <vector>

#include "application/guide_store.hpp"
#include "application/reception.hpp"
#include "application/tuner.hpp"
#include "domain/service_id.hpp"

namespace qvn::application {

/// @brief Reads the events a run of packets announces into a guide store.
class EventReading {
public:
    virtual ~EventReading() = default;
    EventReading(const EventReading&) = delete;
    EventReading& operator=(const EventReading&) = delete;

    /// @brief Reads the event information among packets.
    /// @param packets Whole 188-byte packets, in the order the multiplex carried them.
    virtual void read(std::span<const std::uint8_t> packets) = 0;

protected:
    EventReading() = default;
};

/// @brief Decodes the tables of a multiplex whose packets arrive from anywhere: a network tuner, a bridge, a file.
class MultiplexDecoding {
public:
    virtual ~MultiplexDecoding() = default;
    MultiplexDecoding(const MultiplexDecoding&) = delete;
    MultiplexDecoding& operator=(const MultiplexDecoding&) = delete;

    /// @brief Makes the filter that cuts one service out of the multiplex.
    /// @param service The service kept.
    /// @return The filter.
    [[nodiscard]] virtual std::unique_ptr<ServiceFilter> filter(domain::ServiceId service) const = 0;

    /// @brief Makes the reader of the events the multiplex announces.
    /// @param events The store the events are kept in; it outlives the reader.
    /// @return The reader.
    [[nodiscard]] virtual std::unique_ptr<EventReading> events(GuideStore& events) const = 0;

    /// @brief Lists the services a stretch of the multiplex describes, with the numbers its network gives them.
    /// @param packets Whole 188-byte packets from one multiplex, enough to hold its description tables.
    /// @return The services, or <see cref="TunerError::no_signal"/> when the packets describe none.
    [[nodiscard]] virtual std::expected<std::vector<ScannedService>, TunerError> services(std::span<const std::uint8_t> packets) const = 0;

protected:
    MultiplexDecoding() = default;
};

} // namespace qvn::application