#include "host/service_management.hpp"
#include "host/stop_deadline.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>
#include <type_traits>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace qvn::host {
namespace {

constexpr wchar_t service_name[] = L"qvntuner";

struct CloseService final {
    void operator()(SC_HANDLE handle) const noexcept { CloseServiceHandle(handle); }
};
using ServiceHandle = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, CloseService>;

[[nodiscard]] std::string manager_error(std::string_view operation, DWORD code)
{
    return code == ERROR_ACCESS_DENIED ? std::string(operation) + " requires Windows administrator elevation"
                                     : std::string(operation) + " failed: Windows error " + std::to_string(code);
}

/// @brief Runs until SCM asks the service to stop and publishes SCM status transitions.
class ScmLifecycle final : public application::HostLifecycle {
public:
    explicit ScmLifecycle(const std::atomic_bool& signal) : signal_(signal) {}

    [[nodiscard]] bool register_handler()
    {
        handle_ = RegisterServiceCtrlHandlerExW(service_name, &ScmLifecycle::control, this);
        return handle_ && status(SERVICE_START_PENDING, 0);
    }

    /// @inheritdoc
    void ready(const application::ReadyNotice&) override
    {
        std::scoped_lock lock(mutex_);
        if (!stop_requested() && !status(SERVICE_RUNNING, 0)) {
            throw std::runtime_error("SCM rejected ready status");
        }
    }

    /// @inheritdoc
    [[nodiscard]] bool stop_requested() const override
    {
        return signal_.load(std::memory_order_relaxed) || stop_.load(std::memory_order_relaxed);
    }

    void finish(int outcome)
    {
        std::scoped_lock lock(mutex_);
        static_cast<void>(status(SERVICE_STOPPED, outcome));
    }

private:
    static DWORD WINAPI control(DWORD code, DWORD, LPVOID, LPVOID context)
    {
        auto& self = *static_cast<ScmLifecycle*>(context);
        std::scoped_lock lock(self.mutex_);
        if (code == SERVICE_CONTROL_STOP || code == SERVICE_CONTROL_SHUTDOWN) {
            self.stop_.store(true, std::memory_order_relaxed);
            static_cast<void>(self.status(SERVICE_STOP_PENDING, 0));
            return NO_ERROR;
        }
        if (code == SERVICE_CONTROL_INTERROGATE) {
            static_cast<void>(SetServiceStatus(self.handle_, &self.current_));
            return NO_ERROR;
        }
        return ERROR_CALL_NOT_IMPLEMENTED;
    }

    [[nodiscard]] bool status(DWORD state, int outcome)
    {
        current_ = {};
        current_.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
        current_.dwCurrentState = state;
        current_.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
        current_.dwWin32ExitCode = outcome == 0 ? NO_ERROR : ERROR_SERVICE_SPECIFIC_ERROR;
        current_.dwServiceSpecificExitCode = static_cast<DWORD>(outcome);
        current_.dwWaitHint = state == SERVICE_START_PENDING ? 60000 : (state == SERVICE_STOP_PENDING ? 5000 : 0);
        current_.dwCheckPoint = current_.dwWaitHint == 0 ? 0 : 1;
        return SetServiceStatus(handle_, &current_) != FALSE;
    }

    const std::atomic_bool& signal_;
    std::atomic_bool stop_ = false;
    SERVICE_STATUS_HANDLE handle_ = nullptr;
    SERVICE_STATUS current_{};
    std::mutex mutex_;
};

struct ServiceDispatch final {
    const std::atomic_bool& signal;
    const PlatformService::RunHost& run;
    std::expected<int, std::string> outcome = 1;
};

// SCM supplies no context to its service-main callback.
ServiceDispatch* active_dispatch = nullptr;

void WINAPI service_main(DWORD, LPWSTR*)
{
    auto& dispatch = *active_dispatch;
    ScmLifecycle lifecycle(dispatch.signal);
    if (!lifecycle.register_handler()) {
        dispatch.outcome = std::unexpected(manager_error("SCM handler registration", GetLastError()));
        return;
    }
    const StopDeadline deadline([&lifecycle] { return lifecycle.stop_requested(); }, [&lifecycle] { lifecycle.finish(0); std::_Exit(0); });
    try {
        const int outcome = dispatch.run(lifecycle);
        lifecycle.finish(outcome);
        dispatch.outcome = outcome;
    } catch (const std::exception& error) {
        lifecycle.finish(1);
        dispatch.outcome = std::unexpected(std::string("SCM host failed: ") + error.what());
    }
}

} // namespace

std::expected<std::filesystem::path, std::string> PlatformService::executable_path() const
{
    std::wstring path(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (size == 0 || size >= path.size()) {
        return std::unexpected("cannot resolve executable path for service registration");
    }
    path.resize(size);
    return std::filesystem::path(path);
}

std::expected<void, std::string> PlatformService::install(const ServiceDefinition& definition, bool user) const
{
    if (user) {
        return std::unexpected("--user service installation is only supported by systemd");
    }
    const ServiceHandle manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE));
    if (!manager) {
        return std::unexpected(manager_error("SCM installation", GetLastError()));
    }
    const auto command = definition.windows_command();
    const ServiceHandle service(CreateServiceW(manager.get(), service_name, L"Quven tuner", SERVICE_QUERY_STATUS,
        SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, command.c_str(), nullptr, nullptr, nullptr,
        L"NT AUTHORITY\\LocalService", nullptr));
    if (!service) {
        return std::unexpected(manager_error("SCM installation", GetLastError()));
    }
    return {};
}

std::expected<void, std::string> PlatformService::validate_environment(const ServiceDefinition&, bool) const
{
    return {};
}

std::expected<void, std::string> PlatformService::remove(bool user) const
{
    if (user) {
        return std::unexpected("--user service removal is only supported by systemd");
    }
    const ServiceHandle manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!manager) {
        return std::unexpected(manager_error("SCM removal", GetLastError()));
    }
    const ServiceHandle service(OpenServiceW(manager.get(), service_name, SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE));
    if (!service) {
        return std::unexpected(manager_error("SCM removal", GetLastError()));
    }
    SERVICE_STATUS status{};
    if (!QueryServiceStatus(service.get(), &status)) {
        return std::unexpected(manager_error("SCM service status", GetLastError()));
    }
    if (status.dwCurrentState != SERVICE_STOPPED && status.dwCurrentState != SERVICE_STOP_PENDING
        && !ControlService(service.get(), SERVICE_CONTROL_STOP, &status) && GetLastError() != ERROR_SERVICE_NOT_ACTIVE) {
        return std::unexpected(manager_error("SCM stop before removal", GetLastError()));
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (status.dwCurrentState != SERVICE_STOPPED) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return std::unexpected("SCM service did not stop within five seconds");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!QueryServiceStatus(service.get(), &status)) {
            return std::unexpected(manager_error("SCM service status", GetLastError()));
        }
    }
    if (!DeleteService(service.get())) {
        return std::unexpected(manager_error("SCM removal", GetLastError()));
    }
    return {};
}

std::expected<int, std::string> PlatformService::run(const std::atomic_bool& stop, const RunHost& run_host) const
{
    ServiceDispatch dispatch{stop, run_host};
    active_dispatch = &dispatch;
    SERVICE_TABLE_ENTRYW table[]{{const_cast<LPWSTR>(service_name), &service_main}, {nullptr, nullptr}};
    const BOOL started = StartServiceCtrlDispatcherW(table);
    const DWORD code = GetLastError();
    active_dispatch = nullptr;
    if (!started) {
        return std::unexpected(manager_error("SCM dispatcher", code));
    }
    return dispatch.outcome;
}

} // namespace qvn::host
