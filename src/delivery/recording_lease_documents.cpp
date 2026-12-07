#include "delivery/recording_lease_documents.hpp"

#include <format>
#include <limits>
#include <nlohmann/json.hpp>

#include "delivery/json_text.hpp"

namespace qvn::delivery {

std::optional<std::uint32_t> RecordingLeaseDocuments::channel(std::string_view body) const
{
    using Json = nlohmann::json;
    unsigned keys = 0;
    const auto parsed = Json::parse(body, [&keys](int, Json::parse_event_t event, Json&) {
        if (event == Json::parse_event_t::key) {
            ++keys;
        }
        return true;
    }, false);
    if (!parsed.is_object() || keys != 1 || !parsed.contains("channel") || !parsed["channel"].is_number_unsigned()) {
        return std::nullopt;
    }
    const auto number = parsed["channel"].get<std::uint64_t>();
    if (number == 0 || number > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(number);
}

std::string RecordingLeaseDocuments::render(const application::RecordingLease& lease) const
{
    return std::format(R"({{"lease":{},"channel":{},"tuner":{}}})", JsonText().quoted(lease.id), lease.channel, lease.tuner);
}

void RecordingLeaseDocuments::refuse(application::ChannelOpenError error, httplib::Response& response) const
{
    using application::ChannelOpenError;
    switch (error) {
    case ChannelOpenError::unknown_channel:
    case ChannelOpenError::lease_unknown:
        response.status = httplib::StatusCode::NotFound_404;
        break;
    case ChannelOpenError::tuner_busy:
    case ChannelOpenError::lease_channel_mismatch:
        response.status = httplib::StatusCode::Conflict_409;
        break;
    case ChannelOpenError::recording_disabled:
        response.status = httplib::StatusCode::Forbidden_403;
        break;
    case ChannelOpenError::plp_required:
    case ChannelOpenError::plp_unsupported:
    case ChannelOpenError::no_signal:
    case ChannelOpenError::failed:
        response.status = httplib::StatusCode::ServiceUnavailable_503;
        break;
    }
    response.set_content(std::format(R"({{"code":"{}"}})", application::code_of(error)), "application/json");
}

} // namespace qvn::delivery
