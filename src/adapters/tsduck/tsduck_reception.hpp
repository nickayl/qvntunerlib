#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "application/guide_store.hpp"
#include "application/reception.hpp"
#include "application/signal_board.hpp"

namespace qvn::adapters {

class TsduckPlatform;

/// @brief Makes TSDuck streams and filters for the tuners of this machine.
class TsduckReception final : public application::ReceptionFactory {
public:
    /// @brief Makes the factory of some devices.
    /// @param devices The devices as TSDuck names them, one per tuner index.
    /// @param lock_wait The longest wait for a lock.
    /// @param events The store the events every tuner reads are kept in; it outlives this object.
    /// @param signal The board every tuner reads its signal onto; it outlives this object.
    /// @param platform The shared platform; null is refused.
    TsduckReception(std::vector<std::string> devices, std::chrono::milliseconds lock_wait, application::GuideStore& events,
        application::SignalBoard& signal, std::shared_ptr<const TsduckPlatform> platform);

    /// @brief Makes the stream of one tuner.
    /// @param tuner The zero-based index of the tuner.
    /// @param packets Where the packets are published.
    /// @return The stream.
    /// @exception std::out_of_range `tuner` names no device.
    [[nodiscard]] std::unique_ptr<application::MultiplexStream> stream(std::size_t tuner, application::PacketFanOut& packets) override;

    /// @brief Makes the filter of one service.
    /// @param service The service to keep.
    /// @return The filter.
    [[nodiscard]] std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId service) override;

private:
    std::vector<std::string> devices_;
    std::chrono::milliseconds lock_wait_;
    application::GuideStore& events_;
    application::SignalBoard& signal_;
    std::shared_ptr<const TsduckPlatform> platform_;
};

} // namespace qvn::adapters
