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
    /// @brief Replaces every channel from a successful nonempty scan; an empty scan preserves the current snapshot.
    /// @param channels The channels; one without a carrier is left out, and of two with one number the first stays.
    void replace(std::vector<Channel> channels);

    /// @brief Restores channels into an empty line-up; an available line-up remains unchanged.
    /// @param channels The saved channels and carrier mappings.
    void replace_restored(std::vector<Channel> channels);

    /// @brief Gets the services of the line-up, in the order they were given.
    /// @return The numbered services.
    [[nodiscard]] std::vector<NumberedService> services() const override;

    /// @inheritdoc
    [[nodiscard]] LineupOrigin origin() const override;

    /// @brief Gets the complete channel-to-carrier mapping under one lock.
    /// @return A consistent copy of the current line-up.
    [[nodiscard]] std::vector<Channel> snapshot() const;

    /// @brief Finds a channel by its number.
    /// @param number The number the line-up gives the channel.
    /// @return The channel, or nothing when no channel has that number.
    [[nodiscard]] std::optional<Channel> channel(std::uint32_t number) const;

private:
    void replace_with_origin(std::vector<Channel> channels, LineupOrigin origin);
    mutable std::mutex mutex_;
    std::vector<Channel> channels_;
    LineupOrigin origin_ = LineupOrigin::empty;
};

} // namespace qvn::application
