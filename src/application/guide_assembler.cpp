#include "application/guide_assembler.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace qvn::application {

namespace {

using EventKey = std::tuple<std::uint16_t, std::uint16_t, std::uint16_t, std::uint16_t>;

/// @brief Reads a UTF-8 sequence length, or zero when invalid.
/// @param text The encoded text.
/// @param at The byte position.
/// @return The sequence length, or zero.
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

/// @brief Retains the last event announced for each identifier.
/// @param events The announced events.
/// @return The selected events.
std::vector<const GuideEvent*> announced(std::span<const GuideEvent> events)
{
    std::map<EventKey, const GuideEvent*> latest;
    for (const GuideEvent& event : events) {
        if (event.lasts > std::chrono::seconds::zero()) {
            latest[EventKey(event.original_network, event.transport_stream, event.service.value(), event.event)] = &event;
        }
    }
    std::vector<const GuideEvent*> kept;
    kept.reserve(latest.size());
    for (const auto& [key, event] : latest) {
        kept.push_back(event);
    }
    return kept;
}

std::string programme(const GuideEvent& event, std::string_view channel)
{
    std::string written = std::format("  <programme start=\"{}\" stop=\"{}\" channel=\"{}\">\n    <title>{}</title>\n",
        instant(event.starts), instant(event.starts + event.lasts), channel, xml_text(event.title));
    if (!event.description.empty()) {
        written += std::format("    <desc>{}</desc>\n", xml_text(event.description));
    }
    written += "  </programme>\n";
    return written;
}

constexpr std::string_view opening = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tv generator-info-name=\"qvntuner\">\n";

/// @brief Validates the representability of every positive event end.
/// @param events The events to validate.
/// @return Nothing when valid, or the refusal.
std::expected<void, GuideAssemblyError> validate(std::span<const GuideEvent> events)
{
    for (const auto& event : events) {
        if (event.lasts > std::chrono::seconds::zero() && event.starts > std::chrono::sys_seconds::max() - event.lasts) {
            return std::unexpected(GuideAssemblyError::time_overflow);
        }
    }
    return {};
}

} // namespace

std::expected<std::string, GuideAssemblyError> GuideAssembler::assemble(std::span<const GuideEvent> events) const
{
    if (const auto checked = validate(events); !checked) { return std::unexpected(checked.error()); }
    std::vector<const GuideEvent*> ordered = announced(events);
    std::ranges::stable_sort(ordered, [](const GuideEvent* left, const GuideEvent* right) {
        return std::tuple(left->original_network, left->transport_stream, left->service.value(), left->starts)
            < std::tuple(right->original_network, right->transport_stream, right->service.value(), right->starts);
    });

    std::string document(opening);
    std::string previous;
    for (const GuideEvent* event : ordered) {
        const std::string channel = channel_of(*event);
        if (channel != previous) {
            document += std::format("  <channel id=\"{}\"/>\n", channel);
            previous = channel;
        }
    }
    for (const GuideEvent* event : ordered) {
        document += programme(*event, channel_of(*event));
    }
    document += "</tv>\n";
    return document;
}

std::expected<std::string, GuideAssemblyError> GuideAssembler::assemble(std::span<const GuideEvent> events, std::span<const GuideChannel> channels) const
{
    if (const auto checked = validate(events); !checked) { return std::unexpected(checked.error()); }
    using ServiceKey = std::tuple<std::uint16_t, std::uint16_t, std::uint16_t>;
    std::map<ServiceKey, const GuideChannel*> listed;
    std::string document(opening);
    for (const GuideChannel& channel : channels) {
        if (listed.try_emplace(ServiceKey(channel.original_network, channel.transport_stream, channel.service.value()), &channel).second) {
            document += std::format("  <channel id=\"{}\">\n    <display-name>{}</display-name>\n  </channel>\n", channel.number,
                xml_text(channel.name));
        }
    }

    std::vector<std::pair<const GuideChannel*, const GuideEvent*>> ordered;
    for (const GuideEvent* event : announced(events)) {
        const auto channel = listed.find(ServiceKey(event->original_network, event->transport_stream, event->service.value()));
        if (channel != listed.end()) {
            ordered.emplace_back(channel->second, event);
        }
    }
    std::ranges::stable_sort(ordered, [](const auto& left, const auto& right) {
        return std::tuple(left.first->number, left.second->starts) < std::tuple(right.first->number, right.second->starts);
    });
    for (const auto& [channel, event] : ordered) {
        document += programme(*event, std::to_string(channel->number));
    }
    document += "</tv>\n";
    return document;
}

} // namespace qvn::application
