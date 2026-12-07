#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "application/carrier_plan.hpp"

namespace qvn::host {

/// @brief Holds the effective configuration of the host.
struct HostOptions {
    /// @brief The parent process to watch, or zero for standalone mode.
    std::uint32_t parent = 0;
    /// @brief The directory for persistent host data; empty for none.
    std::string data;
    /// @brief A recording that stands for the tuner; empty to use a real one.
    std::string emulate;
    /// @brief The way of receiving, by the name the catalogue holds it under.
    std::string backend = "tsduck";
    /// @brief The tuner or the address the backend receives from, in its own terms.
    std::string device = ":0";
    /// @brief The IPv4 address the device is served on.
    std::string listen = "127.0.0.1";
    /// @brief The port the documents and the channels are served on.
    std::uint16_t port = 5004;
    /// @brief The port the guide and the health of the device are served on.
    std::uint16_t api_port = 5005;
    /// @brief The time each carrier is listened to for its guide before the device is served.
    std::chrono::seconds guide_listen{20};
    /// @brief The longest wait for a tuner to lock or a scan to release it.
    std::chrono::milliseconds lock_wait{8000};
    /// @brief Whether discovery requests on the network are answered.
    bool discovery = false;
    /// @brief Whether the standalone SAT>IP frontend is served.
    bool satip = false;
    /// @brief The RTSP port of the opted-in SAT>IP frontend.
    std::uint16_t satip_port = 8554;
    /// @brief The HTTP port of the SAT>IP device description.
    std::uint16_t satip_description_port = 8555;
    /// @brief The identifier clients keep the device by.
    std::uint32_t device_id = 0x10AB12CD;
    /// @brief The name a person reads.
    std::string name = "Quven tuner";
    /// @brief Whether detail is logged.
    bool verbose = false;
    /// @brief The effective carrier plan, explicit, European default or a recording.
    std::shared_ptr<const application::CarrierPlan> carrier_plan;
};

/// @brief Reads the command line of the host.
class HostOptionsReader final {
public:
    /// @brief The options the host accepts, one per line.
    static constexpr std::string_view usage =
        "usage: qvntuner [--child <parent-pid>] [--data <folder>] [--carrier <spec>... | --emulate <file.ts>] [--backend <name>] [--device <name>] [--listen <ipv4>] [--port <1-65535>]\n"
        "                [--api-port <1-65535>] [--guide-seconds <0-600>] [--lock-wait-ms <1-60000>] [--device-id <8 hex digits>] [--name <text>]\n"
        "                [--satip | --no-satip] [--satip-port <1-65535>] [--satip-description-port <1-65535>] [--discovery | --no-discovery] [--verbose | --no-verbose] [--config <file>]\n"
        "       qvntuner --service --config <file>\n"
        "       qvntuner --install-service --config <absolute file> [--data <absolute folder>] [--user]\n"
        "       qvntuner --remove-service [--user]\n"
        "       qvntuner --version | --build-info | --check-runtime\n";

    /// @brief Reads the arguments that follow the program name.
    /// @param arguments The arguments.
    /// @return Effective options or a named refusal. Standalone mode requires distinct nonzero ports.
    [[nodiscard]] std::expected<HostOptions, std::string> read(std::span<const std::string_view> arguments) const;

    /// @brief Reads arguments and the optional file named by --config.
    /// @param arguments Arguments following the program name.
    /// @return Effective options or a named refusal.
    [[nodiscard]] std::expected<HostOptions, std::string> read_with_file(std::span<const std::string_view> arguments) const;

    /// @brief Reads configuration text before applying command line overrides.
    /// @param arguments Arguments without --config.
    /// @param configuration Key=value text.
    /// @return Effective options or a named refusal.
    [[nodiscard]] std::expected<HostOptions, std::string> read(std::span<const std::string_view> arguments, std::string_view configuration) const;
};

} // namespace qvn::host
