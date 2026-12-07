#pragma once

#include "application/multiplex_decoding.hpp"

namespace qvn::adapters {

/// @brief Decodes DVB tables with TSDuck without binding the caller to its C++ ABI.
class TsduckDecoding final : public application::MultiplexDecoding {
public:
    /// @brief Opens and checks the decoder before any receiver is composed.
    /// @return The decoder or a named failure identifying the unavailable ABI or version.
    [[nodiscard]] static std::expected<std::shared_ptr<TsduckDecoding>, std::string> open();

    [[nodiscard]] std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId service) const override;
    [[nodiscard]] std::unique_ptr<application::EventReading> events(application::GuideStore& events) const override;
    [[nodiscard]] std::expected<std::vector<application::ScannedService>, application::TunerError>
        services(std::span<const std::uint8_t> packets) const override;

private:
    TsduckDecoding() = default;
};

} // namespace qvn::adapters
