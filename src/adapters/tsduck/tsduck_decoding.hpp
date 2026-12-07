#pragma once

#include "application/multiplex_decoding.hpp"

namespace qvn::adapters {

/// @brief Decodes DVB tables with TSDuck without binding the caller to its C++ ABI.
class TsduckDecoding final : public application::MultiplexDecoding {
public:
    [[nodiscard]] std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId service) const override;
    [[nodiscard]] std::unique_ptr<application::EventReading> events(application::GuideStore& events) const override;
    [[nodiscard]] std::expected<std::vector<application::ScannedService>, application::TunerError>
        services(std::span<const std::uint8_t> packets) const override;
};

} // namespace qvn::adapters
