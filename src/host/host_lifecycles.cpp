#include "host/host_lifecycles.hpp"

#include <format>
#include <ostream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <unistd.h>
#endif

namespace qvn::host {

void ConsoleLifecycle::ready(const application::ReadyNotice&) {}

bool ConsoleLifecycle::stop_requested() const
{
    return stop_.load(std::memory_order_relaxed);
}

ChildLifecycle::ChildLifecycle(std::uint32_t parent, const std::atomic_bool& stop, std::ostream& output, void* handle) noexcept
    : parent_(parent), stop_(stop), output_(output), handle_(handle) {}

std::expected<std::unique_ptr<ChildLifecycle>, std::string> ChildLifecycle::watch(
    std::uint32_t parent, const std::atomic_bool& stop, std::ostream& output)
{
    void* handle = nullptr;
#ifdef _WIN32
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return std::unexpected("--child cannot determine parent process");
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    DWORD actual = 0;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == GetCurrentProcessId()) {
            actual = entry.th32ParentProcessID;
            break;
        }
    }
    CloseHandle(snapshot);
    if (parent != 0 && actual == parent) {
        handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent);
    }
    if (!handle) {
        return std::unexpected("--child cannot watch parent process");
    }
    FILETIME born{}, exited{}, kernel{}, user{}, self_born{};
    if (!GetProcessTimes(handle, &born, &exited, &kernel, &user)
        || !GetProcessTimes(GetCurrentProcess(), &self_born, &exited, &kernel, &user)
        || CompareFileTime(&born, &self_born) > 0 || WaitForSingleObject(handle, 0) != WAIT_TIMEOUT) {
        CloseHandle(handle);
        return std::unexpected("--child parent process is no longer running");
    }
#else
    if (parent == 0 || parent != static_cast<std::uint32_t>(getppid())) {
        return std::unexpected("--child does not name the parent process");
    }
#endif
    return std::unique_ptr<ChildLifecycle>(new ChildLifecycle(parent, stop, output, handle));
}

ChildLifecycle::~ChildLifecycle()
{
#ifdef _WIN32
    CloseHandle(handle_);
#endif
}

void ChildLifecycle::ready(const application::ReadyNotice& notice)
{
    if (!announced_ && !stop_requested()) {
        output_ << std::format("{{\"ready\":true,\"api\":{},\"devicePort\":{},\"apiPort\":{}}}\n", notice.api_version, notice.device_port, notice.api_port) << std::flush;
        announced_ = true;
    }
}

bool ChildLifecycle::stop_requested() const
{
    return stop_.load(std::memory_order_relaxed) || parent_gone();
}

bool ChildLifecycle::parent_gone() const
{
#ifdef _WIN32
    return WaitForSingleObject(handle_, 0) != WAIT_TIMEOUT;
#else
    return parent_ != static_cast<std::uint32_t>(getppid());
#endif
}

} // namespace qvn::host
