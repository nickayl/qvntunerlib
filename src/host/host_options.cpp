#include "host/host_options.hpp"

#include <algorithm>
#include <charconv>
#include <optional>

namespace qvn::host {

namespace {

constexpr std::size_t longest_name = 64;
constexpr std::uint64_t emulated_carrier_hertz = 474'000'000;
constexpr std::uint16_t longest_guide_listen = 600;

// Reads a whole unsigned number in a base, or nothing when any character is left over.
template <typename Number>
[[nodiscard]] std::optional<Number> whole(std::string_view text, int base = 10)
{
    Number value{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (text.empty() || parsed.ec != std::errc() || parsed.ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] bool is_ipv4(std::string_view text)
{
    int parts = 0;
    while (!text.empty()) {
        const std::size_t dot = text.find('.');
        const std::string_view part = text.substr(0, dot);
        const auto value = whole<std::uint16_t>(part);
        if (part.size() > 3 || !value || *value > 255) {
            return false;
        }
        ++parts;
        if (dot == std::string_view::npos) {
            return parts == 4;
        }
        text.remove_prefix(dot + 1);
    }
    return false;
}

} // namespace

std::expected<HostOptions, std::string> HostOptionsReader::read(std::span<const std::string_view> arguments) const
{
    HostOptions options;
    bool named_backend = false;
    for (std::size_t at = 0; at < arguments.size(); ++at) {
        const std::string_view option = arguments[at];
        if (option == "--discovery") {
            options.discovery = true;
            continue;
        }
        if (option == "--verbose") {
            options.verbose = true;
            continue;
        }
        if (option != "--carrier" && option != "--emulate" && option != "--backend" && option != "--device" && option != "--listen" && option != "--port" && option != "--api-port" && option != "--guide-seconds"
            && option != "--device-id"
            && option != "--name") {
            return std::unexpected("unknown option: " + std::string(option));
        }
        if (at + 1 == arguments.size()) {
            return std::unexpected("missing value of " + std::string(option));
        }

        const std::string_view value = arguments[++at];
        const std::string refused = "not a value of " + std::string(option) + ": " + std::string(value);
        if (option == "--carrier") {
            const auto hertz = whole<std::uint64_t>(value);
            const auto frequency = hertz ? domain::Frequency::from_hertz(*hertz) : std::unexpected(domain::ValueError::below_range);
            if (!frequency) {
                return std::unexpected(refused);
            }
            if (std::ranges::find(options.carriers, *frequency) == options.carriers.end()) {
                options.carriers.push_back(*frequency);
            }
        } else if (option == "--emulate") {
            if (value.empty()) {
                return std::unexpected(refused);
            }
            options.emulate = value;
        } else if (option == "--backend") {
            const bool word = std::ranges::all_of(value, [](char each) { return each >= 'a' && each <= 'z'; });
            if (value.empty() || value.size() > longest_name || !word) {
                return std::unexpected(refused);
            }
            options.backend = value;
            named_backend = true;
        } else if (option == "--device") {
            if (value.empty()) {
                return std::unexpected(refused);
            }
            options.device = value;
        } else if (option == "--listen") {
            if (!is_ipv4(value)) {
                return std::unexpected(refused);
            }
            options.listen = value;
        } else if (option == "--port") {
            const auto port = whole<std::uint16_t>(value);
            if (!port || *port == 0) {
                return std::unexpected(refused);
            }
            options.port = *port;
        } else if (option == "--api-port") {
            const auto port = whole<std::uint16_t>(value);
            if (!port || *port == 0) {
                return std::unexpected(refused);
            }
            options.api_port = *port;
        } else if (option == "--guide-seconds") {
            const auto seconds = whole<std::uint16_t>(value);
            if (!seconds || *seconds > longest_guide_listen) {
                return std::unexpected(refused);
            }
            options.guide_listen = std::chrono::seconds(*seconds);
        } else if (option == "--device-id") {
            const auto id = whole<std::uint32_t>(value, 16);
            // All ones is the wildcard a client asks every device by.
            if (value.size() != 8 || !id || *id == 0 || *id == 0xFFFFFFFF) {
                return std::unexpected(refused);
            }
            options.device_id = *id;
        } else {
            const bool plain = std::ranges::all_of(value, [](char each) { return each >= 0x20 && each < 0x7F && each != '"' && each != '\\'; });
            if (value.empty() || value.size() > longest_name || !plain) {
                return std::unexpected(refused);
            }
            options.name = value;
        }
    }

    if (!options.emulate.empty() && !options.carriers.empty()) {
        return std::unexpected("--emulate takes the place of --carrier");
    }
    if (options.emulate.empty() && options.carriers.empty()) {
        return std::unexpected("no carrier to scan");
    }
    if (!options.emulate.empty() && named_backend) {
        return std::unexpected("--emulate chooses the backend itself");
    }
    if (!options.emulate.empty()) {
        options.backend = "recording";
        options.device = options.emulate;
        // The recording is one multiplex: a nominal carrier names it.
        options.carriers.push_back(*domain::Frequency::from_hertz(emulated_carrier_hertz));
    }
    if (options.port == options.api_port) {
        return std::unexpected("--port and --api-port name one port");
    }
    return options;
}

} // namespace qvn::host