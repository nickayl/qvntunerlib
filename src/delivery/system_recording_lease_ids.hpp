#pragma once

#include "application/recording_lease_ids.hpp"

namespace qvn::delivery {

/// @brief Obtains recording capability identifiers from the operating system's random source.
class SystemRecordingLeaseIds final : public application::RecordingLeaseIds {
public:
    /// @inheritdoc
    [[nodiscard]] std::optional<std::array<std::uint8_t, 16>> next() override;
};

} // namespace qvn::delivery
