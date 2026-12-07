#include "host/service_management.hpp"
#include "host/stop_deadline.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <thread>

#if defined(__linux__)
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace qvn::host {
#if defined(__linux__)
namespace {

constexpr std::string_view service_name = "qvntuner.service";
constexpr std::string_view marker = "# qvntuner managed service";

[[nodiscard]] std::expected<std::filesystem::path, std::string> unit_path(bool user)
{
    if (!user) {
        if (geteuid() != 0) {
            return std::unexpected("systemd system service registration requires root or --user");
        }
        return std::filesystem::path("/etc/systemd/system") / service_name;
    }
    const char* const configured = std::getenv("XDG_CONFIG_HOME");
    const char* const home = std::getenv("HOME");
    std::filesystem::path root;
    if (configured && std::filesystem::path(configured).is_absolute()) {
        root = configured;
    } else if (home && std::filesystem::path(home).is_absolute()) {
        root = std::filesystem::path(home) / ".config";
    } else {
        return std::unexpected("systemd --user requires an absolute HOME or XDG_CONFIG_HOME");
    }
    return root / "systemd/user" / service_name;
}

[[nodiscard]] std::expected<void, std::string> manager(bool user, std::span<const std::string_view> options)
{
    std::vector<std::string> arguments{"/usr/bin/systemctl"};
    if (user) {
        arguments.emplace_back("--user");
    }
    for (const auto option : options) {
        arguments.emplace_back(option);
    }
    std::vector<char*> argv;
    for (auto& argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    pid_t process{};
    const int spawned = posix_spawn(&process, argv.front(), nullptr, nullptr, argv.data(), environ);
    if (spawned != 0) {
        return std::unexpected("systemctl could not start: " + std::string(std::strerror(spawned)));
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    int status{};
    while (true) {
        const pid_t waited = waitpid(process, &status, WNOHANG);
        if (waited == process) {
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                return {};
            }
            return std::unexpected("systemctl " + arguments[user ? 2 : 1] + " failed");
        }
        if (waited < 0 && errno != EINTR) {
            return std::unexpected("systemctl wait failed");
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            static_cast<void>(kill(process, SIGKILL));
            while (waitpid(process, &status, 0) < 0 && errno == EINTR) {}
            return std::unexpected("systemctl timed out");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

/// @brief Publishes readiness and observes manager stop requests through process signals.
class SystemdLifecycle final : public application::HostLifecycle {
public:
    SystemdLifecycle(const std::atomic_bool& stop, std::string address) : stop_(stop), address_(std::move(address)) {}
    ~SystemdLifecycle() override
    {
        if (ready_) {
            static_cast<void>(notify("STOPPING=1"));
        }
    }

    /// @inheritdoc
    void ready(const application::ReadyNotice&) override
    {
        if (!stop_requested()) {
            if (!notify("READY=1")) {
                throw std::runtime_error("systemd refused ready notification");
            }
            ready_ = true;
        }
    }

    /// @inheritdoc
    [[nodiscard]] bool stop_requested() const override { return stop_.load(std::memory_order_relaxed); }

private:
    [[nodiscard]] bool notify(std::string_view message) const
    {
        sockaddr_un target{};
        target.sun_family = AF_UNIX;
        if (address_.empty() || address_.size() >= sizeof(target.sun_path) || (address_.front() != '/' && address_.front() != '@')) {
            return false;
        }
        std::memcpy(target.sun_path, address_.data(), address_.size());
        const bool abstract = address_.front() == '@';
        if (abstract) {
            target.sun_path[0] = '\0';
        }
        const auto size = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + address_.size() + (abstract ? 0 : 1));
        const int socket_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (socket_fd < 0) {
            return false;
        }
        const auto sent = sendto(socket_fd, message.data(), message.size(), MSG_NOSIGNAL, reinterpret_cast<const sockaddr*>(&target), size);
        close(socket_fd);
        return sent == static_cast<ssize_t>(message.size());
    }

    const std::atomic_bool& stop_;
    std::string address_;
    bool ready_ = false;
};

} // namespace
#endif

std::expected<std::filesystem::path, std::string> PlatformService::executable_path() const
{
#if defined(__linux__)
    std::error_code error;
    const auto path = std::filesystem::canonical("/proc/self/exe", error);
    if (error) {
        return std::unexpected("cannot resolve executable path for service registration");
    }
    return path;
#else
    return std::unexpected("service registration is unsupported on macOS");
#endif
}

std::expected<void, std::string> PlatformService::install([[maybe_unused]] const ServiceDefinition& definition, [[maybe_unused]] bool user) const
{
#if defined(__linux__)
    const auto path = unit_path(user);
    if (!path) {
        return std::unexpected(path.error());
    }
    if (const auto privacy = validate_environment(definition, user); !privacy) {
        return privacy;
    }
    std::error_code error;
    if (user) {
        std::filesystem::create_directories(path->parent_path(), error);
        if (error) {
            return std::unexpected("systemd user unit directory cannot be created: " + error.message());
        }
    }
    const auto unit = definition.systemd_unit(user);
    const int file = open(path->c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (file < 0) {
        return std::unexpected("systemd unit creation refused: " + std::string(std::strerror(errno)));
    }
    const auto written = write(file, unit.data(), unit.size());
    const bool complete = written == static_cast<ssize_t>(unit.size()) && fsync(file) == 0;
    const bool closed = close(file) == 0;
    if (!complete || !closed) {
        static_cast<void>(unlink(path->c_str()));
        return std::unexpected("systemd unit could not be written");
    }
    const std::string_view reload[]{"daemon-reload"};
    const std::string_view enable[]{"enable", service_name};
    if (auto loaded = manager(user, reload); !loaded) {
        static_cast<void>(unlink(path->c_str()));
        return loaded;
    }
    if (auto enabled = manager(user, enable); !enabled) {
        const std::string_view disable[]{"disable", service_name};
        const auto disabled = manager(user, disable);
        const bool removed = unlink(path->c_str()) == 0;
        const auto reloaded = manager(user, reload);
        if (!disabled || !removed || !reloaded) {
            return std::unexpected(enabled.error() + "; registration rollback incomplete");
        }
        return enabled;
    }
    return {};
#else
    return std::unexpected("service installation is unsupported on macOS; use console or child mode");
#endif
}

std::expected<void, std::string> PlatformService::validate_environment([[maybe_unused]] const ServiceDefinition& definition, [[maybe_unused]] bool user) const
{
#if defined(__linux__)
    struct stat info{};
    if (lstat(definition.environment_file().c_str(), &info) != 0) {
        if (errno == ENOENT) { return {}; }
        return std::unexpected("systemd EnvironmentFile could not be inspected");
    }
    const uid_t owner = user ? geteuid() : 0;
    if (!S_ISREG(info.st_mode) || info.st_uid != owner || (info.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        return std::unexpected("systemd EnvironmentFile must be an owner-only regular file (no group or world permissions)");
    }
    return {};
#else
    return std::unexpected("systemd EnvironmentFile is unsupported on macOS");
#endif
}

std::expected<void, std::string> PlatformService::remove([[maybe_unused]] bool user) const
{
#if defined(__linux__)
    const auto path = unit_path(user);
    if (!path) {
        return std::unexpected(path.error());
    }
    struct stat info{};
    if (lstat(path->c_str(), &info) != 0 || !S_ISREG(info.st_mode)) {
        return std::unexpected("systemd unit is not a regular qvntuner service file");
    }
    std::ifstream input(*path);
    std::string first;
    std::getline(input, first);
    if (first != marker) {
        return std::unexpected("systemd unit is not managed by qvntuner");
    }
    const std::string_view disable[]{"disable", "--now", service_name};
    if (auto disabled = manager(user, disable); !disabled) {
        return disabled;
    }
    if (unlink(path->c_str()) != 0) {
        return std::unexpected("systemd unit could not be removed");
    }
    const std::string_view reload[]{"daemon-reload"};
    return manager(user, reload);
#else
    return std::unexpected("service removal is unsupported on macOS; use console or child mode");
#endif
}

std::expected<int, std::string> PlatformService::run([[maybe_unused]] const std::atomic_bool& stop, [[maybe_unused]] const RunHost& run_host) const
{
#if defined(__linux__)
    const char* const address = std::getenv("NOTIFY_SOCKET");
    if (!address || *address == '\0') {
        return std::unexpected("--service requires a systemd notification socket");
    }
    SystemdLifecycle lifecycle(stop, address);
    const StopDeadline deadline([&lifecycle] { return lifecycle.stop_requested(); }, [] { std::_Exit(0); });
    try {
        return run_host(lifecycle);
    } catch (const std::exception& error) {
        return std::unexpected(std::string("systemd host failed: ") + error.what());
    }
#else
    return std::unexpected("service mode is unsupported on macOS; use console or child mode");
#endif
}

} // namespace qvn::host
