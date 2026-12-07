#include "adapters/tsduck/tsduck_event_reader.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "tsDuckContext.h"
#include "tsSection.h"
#include "tsSectionDemux.h"
#include "tsSectionHandlerInterface.h"
#include "tsTSPacket.h"
#include "tsUString.h"

namespace qvn::adapters {

namespace {

constexpr ts::PID event_information_pid = 0x0012;
constexpr std::uint8_t first_event_table = 0x4E;
constexpr std::uint8_t last_event_table = 0x6F;
constexpr std::uint8_t short_event_tag = 0x4D;
constexpr std::size_t event_header = 12;
// Modified Julian date of 1970-01-01.
constexpr int unix_epoch_day = 40587;

[[nodiscard]] std::uint16_t word(const std::uint8_t* at)
{
    return static_cast<std::uint16_t>((at[0] << 8) | at[1]);
}

/// @brief Reads two packed decimal digits within a limit.
/// @param byte The packed digits.
/// @param limit The exclusive upper bound.
/// @return The decoded value, or null when invalid.
[[nodiscard]] std::optional<int> packed(std::uint8_t byte, int limit)
{
    const int tens = byte >> 4;
    const int units = byte & 0x0F;
    const int value = tens * 10 + units;
    return tens > 9 || units > 9 || value >= limit ? std::nullopt : std::optional(value);
}

[[nodiscard]] std::optional<std::chrono::seconds> time_of_day(const std::uint8_t* at, int hours_limit)
{
    const auto hours = packed(at[0], hours_limit);
    const auto minutes = packed(at[1], 60);
    const auto seconds = packed(at[2], 60);
    if (!hours || !minutes || !seconds) {
        return std::nullopt;
    }
    return std::chrono::hours(*hours) + std::chrono::minutes(*minutes) + std::chrono::seconds(*seconds);
}

} // namespace

class TsduckEventReader::Sections final : private ts::SectionHandlerInterface {
public:
    explicit Sections(std::function<void(application::GuideEvent)> accept)
        : accept_(std::move(accept)), demux_(duck_, nullptr, this)
    {
        demux_.addPID(event_information_pid);
    }

    void read(std::span<const std::uint8_t> packets)
    {
        for (std::size_t at = 0; at + ts::PKT_SIZE <= packets.size(); at += ts::PKT_SIZE) {
            if (packets[at] != ts::SYNC_BYTE || (((packets[at + 1] & 0x1F) << 8) | packets[at + 2]) != event_information_pid) {
                continue;
            }
            ts::TSPacket packet;
            std::copy_n(packets.begin() + static_cast<std::ptrdiff_t>(at), ts::PKT_SIZE, packet.b);
            demux_.feedPacket(packet);
        }
    }

private:
    void handleSection(ts::SectionDemux&, const ts::Section& section) override
    {
        const std::uint8_t table = section.tableId();
        if (!section.isValid() || !section.isLongSection() || table < first_event_table || table > last_event_table
            || section.payloadSize() < 6) {
            return;
        }

        const std::uint8_t* const payload = section.payload();
        const std::size_t size = section.payloadSize();
        const std::uint16_t service = section.tableIdExtension();
        const std::uint16_t transport_stream = word(payload);
        const std::uint16_t original_network = word(payload + 2);
        for (std::size_t at = 6; at + event_header <= size;) {
            const std::uint8_t* const event = payload + at;
            const std::size_t descriptors = word(event + 10) & 0x0FFFu;
            at += event_header;
            if (descriptors > size - at) {
                return;
            }

            const auto start = time_of_day(event + 4, 24);
            const auto length = time_of_day(event + 7, 100);
            if (start && length) {
                application::GuideEvent read{original_network, transport_stream, domain::ServiceId(service), word(event),
                    std::chrono::sys_days(std::chrono::days(word(event + 2) - unix_epoch_day)) + *start, *length, {}, {}};
                read_text(payload + at, descriptors, read);
                accept_(std::move(read));
            }
            at += descriptors;
        }
    }

    /// @brief Reads the first complete short event descriptor.
    /// @param descriptors The descriptor bytes.
    /// @param size The byte count.
    /// @param event The destination event.
    void read_text(const std::uint8_t* descriptors, std::size_t size, application::GuideEvent& event) const
    {
        for (std::size_t at = 0; at + 2 <= size;) {
            const std::uint8_t tag = descriptors[at];
            const std::size_t length = descriptors[at + 1];
            const std::uint8_t* const body = descriptors + at + 2;
            at += 2 + length;
            if (at > size) {
                return;
            }
            if (tag != short_event_tag || length < 5) {
                continue;
            }
            const std::size_t title = body[3];
            if (4 + title + 1 > length) {
                continue;
            }
            const std::size_t text = body[4 + title];
            if (4 + title + 1 + text > length) {
                continue;
            }
            event.title = decoded(body + 4, title);
            event.description = decoded(body + 5 + title, text);
            return;
        }
    }

    /// @brief Decodes broadcast text and replaces line breaks with spaces.
    /// @param text The encoded bytes.
    /// @param size The byte count.
    /// @return The decoded text.
    [[nodiscard]] std::string decoded(const std::uint8_t* text, std::size_t size) const
    {
        ts::UString read = duck_.decoded(text, size);
        std::erase_if(read, [](char16_t each) { return each >= 0x80 && each <= 0x9F && each != 0x8A; });
        std::ranges::replace_if(read, [](char16_t each) { return each == 0x8A || each == u'\n' || each == u'\r'; }, u' ');
        return read.toUTF8();
    }

    std::function<void(application::GuideEvent)> accept_;
    ts::DuckContext duck_;
    ts::SectionDemux demux_;
};

TsduckEventReader::TsduckEventReader(application::GuideStore& events, std::function<std::chrono::sys_seconds()> clock)
    : TsduckEventReader([&events, clock = std::move(clock)](application::GuideEvent event) {
        static_cast<void>(events.put(std::move(event), clock()));
    })
{
}

TsduckEventReader::TsduckEventReader(std::function<void(application::GuideEvent)> accept)
    : sections_(std::make_unique<Sections>(std::move(accept)))
{
}

TsduckEventReader::~TsduckEventReader() = default;

void TsduckEventReader::read(std::span<const std::uint8_t> packets)
{
    sections_->read(packets);
}

} // namespace qvn::adapters
