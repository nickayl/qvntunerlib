#include "delivery/satip_transport.hpp"

#include <algorithm>
#include <charconv>
#include <string>

namespace qvn::delivery {
namespace {

std::string_view trim(std::string_view value)
{
    const auto start = value.find_first_not_of(" \t");
    if (start == value.npos) { return {}; }
    return value.substr(start, value.find_last_not_of(" \t") - start + 1);
}

std::optional<std::uint16_t> port(std::string_view text)
{
    std::uint32_t value = 0;
    if (text.empty()) { return std::nullopt; }
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value == 0 || value > 65535) {
        return std::nullopt;
    }
    return static_cast<std::uint16_t>(value);
}

std::optional<SatIpTransport> fields(std::string_view value)
{
    const auto separator = value.find(';');
    const auto profile = trim(value.substr(0, separator));
    if ((profile != "rtp/avp" && profile != "rtp/avp/udp") || separator == value.npos) { return std::nullopt; }
    value.remove_prefix(separator + 1);
    bool unicast = false;
    bool mode = false;
    std::optional<SatIpTransport> ports;
    while (!value.empty()) {
        const auto end = value.find(';');
        const auto field = trim(value.substr(0, end));
        if (field == "unicast" && !unicast) {
            unicast = true;
        } else if ((field == "mode=play" || field == "mode=\"play\"") && !mode) {
            mode = true;
        } else if (field.starts_with("client_port=") && !ports) {
            const auto pair = field.substr(12);
            const auto dash = pair.find('-');
            if (dash == pair.npos) { return std::nullopt; }
            const auto rtp = port(pair.substr(0, dash));
            const auto rtcp = port(pair.substr(dash + 1));
            if (!rtp || !rtcp || *rtp % 2 != 0 || static_cast<unsigned>(*rtcp) != static_cast<unsigned>(*rtp) + 1) {
                return std::nullopt;
            }
            ports = SatIpTransport{*rtp, *rtcp};
        } else {
            return std::nullopt;
        }
        if (end == value.npos) { break; }
        value.remove_prefix(end + 1);
        if (value.empty()) { return std::nullopt; }
    }
    return unicast ? ports : std::nullopt;
}

} // namespace

std::optional<SatIpTransport> SatIpTransport::read(std::string_view request)
{
    std::optional<SatIpTransport> parsed;
    while (!request.empty()) {
        const auto end = request.find("\r\n");
        const auto line = request.substr(0, end);
        if (line.empty()) { break; }
        if (line.size() > 1024) { return std::nullopt; }
        std::string lower(line);
        std::ranges::transform(lower, lower.begin(), [](unsigned char value) {
            return static_cast<char>(value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value);
        });
        if (lower.starts_with("transport:")) {
            if (parsed) { return std::nullopt; }
            parsed = fields(trim(std::string_view(lower).substr(10)));
            if (!parsed) { return std::nullopt; }
        }
        if (end == request.npos) { break; }
        request.remove_prefix(end + 2);
    }
    return parsed;
}

} // namespace qvn::delivery
