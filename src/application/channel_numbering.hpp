#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "domain/lcn.hpp"
#include "domain/service_id.hpp"

namespace qvn::application {

/// @brief Describes a service as a scan found it.
struct ScannedService {
    /// @brief The network the service was first carried by.
    std::uint16_t original_network;
    /// @brief The transport stream that carries the service.
    std::uint16_t transport_stream;
    /// @brief The service inside its transport stream.
    domain::ServiceId service;
    /// @brief The number the network gave the service, or none.
    std::optional<domain::Lcn> lcn;
    /// @brief The name the service announces, empty when it announces none.
    std::string name;
};

/// @brief Pairs a scanned service with the one number a viewer reaches it by.
struct NumberedService {
    /// @brief The service.
    ScannedService service;
    /// @brief The number given to the service, unique in the line-up.
    std::uint32_t number;
};

/// @brief Gives every scanned service one number, whatever the networks claimed.
class ChannelNumbering final {
public:
    /// @brief Numbers the services of a scan.
    /// @param services The services, in any order.
    /// @return The services ordered by their number: a network's number goes to the claimant with the
    /// lowest network, stream and service identifiers, and the others follow the highest claimed number
    /// in that same order, the services with no number last.
    [[nodiscard]] std::vector<NumberedService> number(std::span<const ScannedService> services) const;
};

} // namespace qvn::application