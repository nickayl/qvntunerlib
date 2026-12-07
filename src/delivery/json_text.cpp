#include "delivery/json_text.hpp"

#include <format>

namespace qvn::delivery {

std::string JsonText::quoted(std::string_view text) const
{
    std::string written = "\"";
    for (const char each : text) {
        const auto code = static_cast<unsigned char>(each);
        if (each == '"' || each == '\\') {
            written += '\\';
            written += each;
        } else if (code < 0x20) {
            written += std::format("\\u{:04x}", code);
        } else {
            written += each;
        }
    }
    written += '"';
    return written;
}

} // namespace qvn::delivery