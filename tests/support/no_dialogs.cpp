// Disable modal loader and crash dialogs in tests.
#if defined(_WIN32)
#include <windows.h>
namespace {
struct NoNativeDialogs {
    NoNativeDialogs() noexcept
    {
        SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    }
};
const NoNativeDialogs no_native_dialogs;
}
#endif

// Route CRT assertions and aborts to stderr.

#if defined(_MSC_VER)

#include <crtdbg.h>
#include <cstdlib>
#include <initializer_list>

namespace {

struct ReportsToTheErrorStream {
    ReportsToTheErrorStream() noexcept
    {
        for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
            _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
            _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
        }
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    }
};

const ReportsToTheErrorStream reports_to_the_error_stream;

} // namespace

#endif
