#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <span>
#include <string>

#include "domain/service_id.hpp"

namespace qvn::application {

/// @brief Names a guide assembly refusal.
enum class GuideAssemblyError {
    /// @brief An event end cannot be represented.
    time_overflow,
};

/// @brief Describes one event of a service as the air announced it.
struct GuideEvent {
    /// @brief The network the service was first carried by.
    std::uint16_t original_network;
    /// @brief The transport stream that carries the service.
    std::uint16_t transport_stream;
    /// @brief The service the event belongs to.
    domain::ServiceId service;
    /// @brief The identifier the service gives the event.
    std::uint16_t event;
    /// @brief The instant the event starts, in universal time.
    std::chrono::sys_seconds starts;
    /// @brief The length of the event.
    std::chrono::seconds lasts;
    /// @brief The title, in UTF-8 as far as the broadcaster kept to it.
    std::string title;
    /// @brief The description, empty when the air gave none.
    std::string description;
};

/// @brief Names the channel a guide writes the events of one service under.
struct GuideChannel {
    /// @brief The network the service was first carried by.
    std::uint16_t original_network;
    /// @brief The transport stream that carries the service.
    std::uint16_t transport_stream;
    /// @brief The service.
    domain::ServiceId service;
    /// @brief The number of the channel, which the guide identifies it by.
    std::uint32_t number;
    /// @brief The name a person reads.
    std::string name;
};

/// @brief Writes the events of a scan as an XMLTV document.
class GuideAssembler final {
public:
    /// @brief Assembles the guide.
    /// @param events The events, in any order; an event announced twice is written once, as last announced.
    /// @return An XMLTV document in UTF-8: channels named `network.stream.service`, programmes ordered by
    /// channel and start, times in universal time, text escaped, bytes that are not UTF-8 replaced by
    /// U+FFFD and control characters dropped. Events of no length are left out; an overflowing end is refused.
    [[nodiscard]] std::expected<std::string, GuideAssemblyError> assemble(std::span<const GuideEvent> events) const;

    /// @brief Assembles the guide of the channels given.
    /// @param events The events, in any order; an event announced twice is written once, as last announced.
    /// @param channels The channels, in the order to write them; of two naming one service the first stands.
    /// @return An XMLTV document in UTF-8: each channel identified by its number and carrying its name,
    /// programmes ordered by channel and start under the same rules as the other form. Events of a
    /// service no channel names are left out; an overflowing end is refused.
    [[nodiscard]] std::expected<std::string, GuideAssemblyError> assemble(std::span<const GuideEvent> events, std::span<const GuideChannel> channels) const;
};

} // namespace qvn::application
