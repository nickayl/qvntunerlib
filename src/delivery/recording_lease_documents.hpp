#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <httplib.h>

#include "application/recording_leases.hpp"

namespace qvn::delivery {

/// @brief Translates the recording lease role to its version-one HTTP documents.
class RecordingLeaseDocuments final {
public:
    /// @brief Parses a request to claim a channel.
    /// @param body The JSON request.
    /// @return Its channel, or none when malformed, duplicated or outside its range.
    [[nodiscard]] std::optional<std::uint32_t> channel(std::string_view body) const;
    /// @brief Renders one returned lease.
    /// @param lease The descriptor.
    /// @return Its JSON document.
    [[nodiscard]] std::string render(const application::RecordingLease& lease) const;
    /// @brief Sets the stable native refusal.
    /// @param error The application refusal.
    /// @param response The HTTP answer to write.
    void refuse(application::ChannelOpenError error, httplib::Response& response) const;
};

} // namespace qvn::delivery
