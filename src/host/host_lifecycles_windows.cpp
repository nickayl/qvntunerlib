#include "host/host_lifecycles.hpp"

#include <utility>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

namespace qvn::host {

class ChildLifecycle::ParentWatch final {
public:
    explicit ParentWatch(HANDLE handle) noexcept : handle_(handle) {}
    ~ParentWatch() { CloseHandle(handle_); }
    [[nodiscard]] bool gone() const { return WaitForSingleObject(handle_, 0) != WAIT_TIMEOUT; }
private:
    HANDLE handle_;
};

ChildLifecycle::ChildLifecycle(std::unique_ptr<ParentWatch> parent, const std::atomic_bool& stop, std::ostream& output) noexcept
    : parent_(std::move(parent)), stop_(stop), output_(output) {}

ChildLifecycle::~ChildLifecycle() = default;

std::expected<std::unique_ptr<ChildLifecycle>, std::string> ChildLifecycle::watch(
    std::uint32_t parent, const std::atomic_bool& stop, std::ostream& output)
{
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
    if (parent == 0 || actual != parent) {
        return std::unexpected("--child does not name the parent process");
    }
    const HANDLE handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent);
    if (!handle) {
        return std::unexpected("--child cannot watch parent process");
    }
    auto watched = std::make_unique<ParentWatch>(handle);
    FILETIME born{}, exited{}, kernel{}, user{}, self_born{};
    if (!GetProcessTimes(handle, &born, &exited, &kernel, &user)
        || !GetProcessTimes(GetCurrentProcess(), &self_born, &exited, &kernel, &user)
        || CompareFileTime(&born, &self_born) > 0 || watched->gone()) {
        return std::unexpected("--child parent process is no longer running");
    }
    return std::unique_ptr<ChildLifecycle>(new ChildLifecycle(std::move(watched), stop, output));
}

bool ChildLifecycle::parent_gone() const { return parent_->gone(); }

} // namespace qvn::host
