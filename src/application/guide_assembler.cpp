#include "application/guide_assembler.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <tuple>
#include <vector>

namespace qvn::application {

namespace {

using EventKey = std::tuple<std::uint16_t, std::uint16_t, std::uint16_t, std::uint16_t>;

// Reads one UTF-8 sequence; zero when the bytes at the position are not one.
std::size_t sequence_length(std::string_view text, std::size_t at)
{
    const auto lead = static_cast<unsigned char>(text[at]);
    const std::size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
    if (length == 0 || at + length > text.size()) {
        return 0;
    }
    std::uint32_t scalar = length == 1 ? lead : lead & (0xFFu >> (length + 1));
    for (std::size_t next = 1; next < length; ++next) {
        const auto byte = static_cast<unsigned char>(text[at + next]);
        if ((byte >> 6) != 0x2) {
            return 0;
        }
        scalar = (scalar << 6) | (byte & 0x3Fu);
    }
    static constexpr std::uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
    const bool surrogate = scalar >= 0xD800 && scalar <= 0xDFFF;
    return scalar < least[length] || scalar > 0x10FFFF || surrogate ? 0 : length;
}

std::string xml_text(std::string_view text)
{
    std::string written;
    written.reserve(text.size());
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t length = sequence_length(text, at);
        if (length == 0) {
            written += "\xEF\xBF\xBD";
            ++at;
            continue;
        }
        const char first = text[at];
        if (length == 1) {
            const auto code = static_cast<unsigned char>(first);
            if (first == '&') {
                written += "&amp;";
            } else if (first == '<') {
                written += "&lt;";
            } else if (first == '>') {
                written += "&gt;";
            } else if (first == '"') {
                written += "&quot;";
            } else if (code >= 0x20 || first == '\n' || first == '\t') {
                written += first;
            }
        } else {
            written.append(text.substr(at, length));
        }
        at += length;
    }
    return written;
}

std::string channel_of(const GuideEvent& event)
{
    return std::format("{}.{}.{}", event.original_network, event.transport_stream, event.service.value());
}

std::string instant(std::chrono::sys_seconds time)
{
    return std::format("{:%Y%m%d%H%M%S} +0000", time);
}

} // namespace

std::string GuideAssembler::assemble(std::span<const GuideEvent> events) const
{
    std::map<EventKey, const GuideEvent*> latest;
    for (const GuideEvent& event : events) {
        if (event.lasts > std::chrono::seconds::zero()) {
            latest[EventKey(event.original_network, event.transport_stream, event.service.value(), event.event)] = &event;
        }
    }

    std::vector<const GuideEvent*> ordered;
    ordered.reserve(latest.size());
    for (const auto& [key, event] : latest) {
        ordered.push_back(event);
    }
    std::ranges::stable_sort(ordered, [](const GuideEvent* left, const GuideEvent* right) {
        return std::tuple(left->original_network, left->transport_stream, left->service.value(), left->starts)
            < std::tuple(right->original_network, right->transport_stream, right->service.value(), right->starts);
    });

    std::string document = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tv generator-info-name=\"qvntuner\">\n";
    std::string previous;
    for (const GuideEvent* event : ordered) {
        const std::string channel = channel_of(*event);
        if (channel != previous) {
            document += std::format("  <channel id=\"{}\"/>\n", channel);
            previous = channel;
        }
    }
    for (const GuideEvent* event : ordered) {
        document += std::format("  <programme start=\"{}\" stop=\"{}\" channel=\"{}\">\n    <title>{}</title>\n",
            instant(event->starts), instant(event->starts + event->lasts), channel_of(*event), xml_text(event->title));
        if (!event->description.empty()) {
            document += std::format("    <desc>{}</desc>\n", xml_text(event->description));
        }
        document += "  </programme>\n";
    }
    document += "</tv>\n";
    return document;
}

} // namespace qvn::application