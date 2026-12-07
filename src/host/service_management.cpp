#include "host/service_management.hpp"

#include <algorithm>
#include <utility>

namespace qvn::host {
namespace {

[[nodiscard]] bool safe_path(const std::filesystem::path& path)
{
    const auto text = path.generic_u8string();
    return path.is_absolute() && std::ranges::none_of(text, [](char8_t c) { return c < 0x20 || c == 0x7f; });
}

[[nodiscard]] std::wstring quote_windows(std::wstring_view value)
{
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : value) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        result.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        result += c;
    }
    result.append(slashes * 2, L'\\');
    result += L'"';
    return result;
}

[[nodiscard]] std::string quote_systemd(const std::filesystem::path& path)
{
    const auto bytes = path.generic_u8string();
    std::string result = "\"";
    for (const char8_t c : bytes) {
        if (c == u8'%') {
            result += "%%";
        } else if (c == u8'"' || c == u8'\\') {
            result += '\\';
            result += static_cast<char>(c);
        } else {
            result += static_cast<char>(c);
        }
    }
    result += '"';
    return result;
}

[[nodiscard]] std::string systemd_environment_path(const std::filesystem::path& path)
{
    const auto bytes = path.generic_u8string();
    std::string result;
    for (const char8_t c : bytes) {
        if (c == u8'%') {
            result += '%';
        }
        result += static_cast<char>(c);
    }
    return result;
}

} // namespace

std::expected<ServiceCommand, std::string> ServiceCommandReader::read(std::span<const std::string_view> arguments) const
{
    ServiceCommand result;
    if (!arguments.empty()) {
        if (arguments.front() == "--service") {
            result.action = ServiceAction::run;
        } else if (arguments.front() == "--install-service") {
            result.action = ServiceAction::install;
        } else if (arguments.front() == "--remove-service") {
            result.action = ServiceAction::remove;
        }
        if (result.action != ServiceAction::none) {
            arguments = arguments.subspan(1);
        }
    }
    result.host_arguments.assign(arguments.begin(), arguments.end());
    if (result.action == ServiceAction::none || result.action == ServiceAction::run) {
        return result;
    }
    for (std::size_t at = 0; at < result.host_arguments.size(); ++at) {
        const auto option = result.host_arguments[at];
        if (option == "--user" && !result.user) {
            result.user = true;
            continue;
        }
        if (result.action != ServiceAction::install || (option != "--config" && option != "--data")) {
            return std::unexpected("unsupported service registration argument: " + std::string(option));
        }
        auto& path = option == "--config" ? result.configuration : result.data;
        if (!path.empty() || at + 1 == result.host_arguments.size()) {
            return std::unexpected("duplicate or missing value of " + std::string(option));
        }
        path = std::filesystem::path(result.host_arguments[++at]);
        if (!safe_path(path)) {
            return std::unexpected(std::string(option) + " requires an absolute path without control characters");
        }
    }
    if (result.action == ServiceAction::install && result.configuration.empty()) {
        return std::unexpected("--install-service requires --config <absolute file>");
    }
    return result;
}

ServiceDefinition::ServiceDefinition(std::filesystem::path executable, std::filesystem::path configuration)
    : executable_(std::move(executable)), configuration_(std::move(configuration)) {}

std::expected<ServiceDefinition, std::string> ServiceDefinition::make(std::filesystem::path executable, std::filesystem::path configuration)
{
    if (!safe_path(executable) || !safe_path(configuration)) {
        return std::unexpected("service requires absolute executable and configuration paths without control characters");
    }
    if (configuration.generic_u8string().find_first_of(u8"*?[]\\") != std::u8string::npos) {
        return std::unexpected("service configuration path must not contain environment-file glob characters");
    }
    return ServiceDefinition(std::move(executable), std::move(configuration));
}

std::wstring ServiceDefinition::windows_command() const
{
    return quote_windows(executable_.wstring()) + L" --service --config " + quote_windows(configuration_.wstring());
}

std::string ServiceDefinition::systemd_unit(bool user) const
{
    return "# qvntuner managed service\n[Unit]\nDescription=Quven tuner\nAfter=network.target\n\n[Service]\n"
        "Type=notify\nNotifyAccess=main\nExecStart=:" + quote_systemd(executable_) + " --service --config " + quote_systemd(configuration_)
        + "\nEnvironmentFile=-" + systemd_environment_path(environment_file()) + "\nTimeoutStopSec=5\nRestart=on-failure\nNoNewPrivileges=true\n"
        + (user ? "" : "DynamicUser=yes\nSupplementaryGroups=video\nStateDirectory=qvntuner\nProtectSystem=strict\nProtectHome=true\nPrivateTmp=true\nDevicePolicy=closed\nDeviceAllow=char-DVB rw\nRestrictAddressFamilies=AF_INET AF_UNIX AF_NETLINK\n")
        + "\n[Install]\nWantedBy="
        + (user ? "default.target\n" : "multi-user.target\n");
}

std::filesystem::path ServiceDefinition::environment_file() const
{
    auto environment = configuration_;
    environment += ".env";
    return environment;
}

} // namespace qvn::host
