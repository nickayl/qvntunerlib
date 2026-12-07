#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "application/lineup_source.hpp"
#include "domain/multiplex.hpp"

namespace qvn::application {

/// @brief Pairs a channel of the line-up with the multiplex a tuner locks to for it.
struct Channel {
    /// @brief The service and its number.
    NumberedService numbered;
    /// @brief The multiplex that carries the service.
    std::shared_ptr<const domain::Multiplex> carrier;
};

/// @brief Holds the channels the last scan found; safe to read while another thread replaces them.
class Lineup final : public LineupSource {
public:
    /// @brief Replaces every channel.
    /// @param channels The channels; one without a carrier is left out, and of two with one number the first stays.
    void replace(std::vector<Channel> channels);

    /// @brief Gets the services of the line-up, in the order they were given.
    /// @return The numbered services.
    [[nodiscard]] std::vector<NumberedService> services() const override;

    /// @brief Finds a channel by its number.
    /// @param number The number the line-up gives the channel.
    /// @return The channel, or nothing when no channel has that number.
    [[nodiscard]] std::optional<Channel> channel(std::uint32_t number) const;

private:
    mutable std::mutex mutex_;
    std::vector<Channel> channels_;
};

} // namespace qvn::application