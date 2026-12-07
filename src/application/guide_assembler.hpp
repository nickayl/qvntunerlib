#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <string>

#include "domain/service_id.hpp"

namespace qvn::application {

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

/// @brief Writes the events of a scan as an XMLTV document.
class GuideAssembler final {
public:
    /// @brief Assembles the guide.
    /// @param events The events, in any order; an event announced twice is written once, as last announced.
    /// @return An XMLTV document in UTF-8: channels named `network.stream.service`, programmes ordered by
    /// channel and start, times in universal time, text escaped, bytes that are not UTF-8 replaced by
    /// U+FFFD and control characters dropped. Events of no length are left out.
    [[nodiscard]] std::string assemble(std::span<const GuideEvent> events) const;
};

} // namespace qvn::application