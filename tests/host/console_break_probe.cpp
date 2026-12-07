#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

class Handle final {
public:
    explicit Handle(HANDLE value) noexcept : value_(value) {}
    ~Handle() { if (valid()) { CloseHandle(value_); } }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    [[nodiscard]] bool valid() const { return value_ != nullptr && value_ != INVALID_HANDLE_VALUE; }
    [[nodiscard]] HANDLE get() const { return value_; }
private:
    HANDLE value_;
};

BOOL WINAPI ignore_break(DWORD event) { return event == CTRL_BREAK_EVENT || event == CTRL_C_EVENT; }

int fail(std::string_view what, HANDLE child = nullptr)
{
    if (child && WaitForSingleObject(child, 0) == WAIT_TIMEOUT) {
        TerminateProcess(child, 1);
        WaitForSingleObject(child, 1000);
    }
    std::cerr << what << '\n';
    return 1;
}

} // namespace

int main(int argc, char** argv)
{
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc != 4 && argc != 5) { return fail("expected executable, recording, working directory and optional ctrl-c"); }
    const DWORD signal = argc == 5 && std::string_view(argv[4]) == "ctrl-c" ? CTRL_C_EVENT : CTRL_BREAK_EVENT;
    const std::filesystem::path executable(argv[1]), recording(argv[2]), work(argv[3]);
    const auto output = work / "break.ready";
    const auto errors = work / "break.log";
    SECURITY_ATTRIBUTES inheritance{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    const Handle stdout_file(CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritance,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    const Handle stderr_file(CreateFileW(errors.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritance,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    const Handle stdin_file(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritance,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!stdout_file.valid() || !stderr_file.valid() || !stdin_file.valid()) { return fail("cannot open fixture pipes"); }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = stdin_file.get();
    startup.hStdOutput = stdout_file.get();
    startup.hStdError = stderr_file.get();
    PROCESS_INFORMATION info{};
    if (!SetEnvironmentVariableW(L"QVNTUNER_TOKEN", L"fixture-only-not-a-production-secret")) { return fail("cannot set fixture token"); }
    std::wstring command = L"\"" + executable.wstring() + L"\" --child " + std::to_wstring(GetCurrentProcessId())
        + L" --emulate \"" + recording.wstring() + L"\" --verbose";
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NEW_CONSOLE, nullptr, nullptr, &startup, &info)) {
        return fail("cannot create a private child console");
    }
    const Handle child(info.hProcess), thread(info.hThread);
    bool ready = false;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (!ready && std::chrono::steady_clock::now() < until && WaitForSingleObject(child.get(), 0) == WAIT_TIMEOUT) {
        std::ifstream notice(output);
        std::string line;
        std::getline(notice, line);
        ready = line.starts_with("{\"ready\":true,");
        if (!ready) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    }
    if (!ready) { return fail("child never announced readiness", child.get()); }
    // Only the fixture child and this helper share this console.
    FreeConsole();
    if (!AttachConsole(info.dwProcessId) || !SetConsoleCtrlHandler(ignore_break, TRUE)
        || !GenerateConsoleCtrlEvent(signal, 0)) {
        return fail("cannot deliver control event on the private console", child.get());
    }
    const DWORD stopped = WaitForSingleObject(child.get(), 5000);
    FreeConsole();
    DWORD code{};
    if (stopped != WAIT_OBJECT_0 || !GetExitCodeProcess(child.get(), &code) || code != 0) {
        return fail("Control event did not produce a clean exit within five seconds", child.get());
    }
    std::ifstream notice(output);
    std::string first, extra;
    if (!std::getline(notice, first) || std::getline(notice, extra)) { return fail("stdout did not contain exactly one line"); }
    return 0;
}
