#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>

#include "application/guide_store.hpp"

namespace qvn::adapters {

/// @brief Reads the events a multiplex announces into a guide store.
class TsduckEventReader final {
public:
    /// @brief Initializes a reader.
    /// @param events The store the events are kept in; it outlives this object.
    /// @param clock Answers the present instant, in universal time.
    TsduckEventReader(application::GuideStore& events, std::function<std::chrono::sys_seconds()> clock);

    ~TsduckEventReader();

    /// @brief Reads the event information among the packets of a multiplex.
    /// @param packets Whole 188-byte packets, as the multiplex carried them. A section whose checksum is
    /// wrong is passed over, and so is an event whose start or length is not a date or a time.
    void read(std::span<const std::uint8_t> packets);

private:
    class Sections;
    std::unique_ptr<Sections> sections_;
};

} // namespace qvn::adapters