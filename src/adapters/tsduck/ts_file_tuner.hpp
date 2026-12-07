#pragma once

#include <filesystem>
#include <span>

#include "application/tuner.hpp"

namespace qvn::adapters {

/// @brief Stands for a tuner by reading a recorded transport stream, whatever carrier it is tuned to.
class TsFileTuner final : public application::Tuner {
public:
    /// @brief Initializes a tuner over a file.
    /// @param recording The transport stream of one multiplex, in 188-byte packets.
    explicit TsFileTuner(std::filesystem::path recording);

    /// @brief Locks onto the recording.
    /// @param multiplex Ignored: a recording holds one multiplex.
    /// @return Nothing once locked; <see cref="application::TunerError::gone"/> when the file cannot be opened,
    /// <see cref="application::TunerError::no_signal"/> when it does not begin as a transport stream.
    [[nodiscard]] std::expected<void, application::TunerError> tune(const domain::Multiplex& multiplex) override;

    /// @brief Reads the services the recording announces, with the channel numbers its network table carries.
    /// @return The services; <see cref="application::TunerError::no_signal"/> when no description table is found.
    [[nodiscard]] std::expected<std::vector<application::ScannedService>, application::TunerError> read_services() override;

    /// @brief Decodes the description of services in whole transport packets.
    [[nodiscard]] static std::expected<std::vector<application::ScannedService>, application::TunerError>
        services(std::span<const std::uint8_t> packets);

private:
    std::filesystem::path recording_;
};

} // namespace qvn::adapters
