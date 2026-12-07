#include "host/atomic_snapshot_file.hpp"

#include <atomic>
#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace qvn::host {

std::expected<void, std::string> AtomicSnapshotFile::replace(std::string_view contents) const
{
    static std::atomic_uint64_t sequence{0};
    std::filesystem::path temporary;
    HANDLE handle = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 16; ++attempt) {
        temporary = path_;
        temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(sequence.fetch_add(1, std::memory_order_relaxed));
        handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) { break; }
    }
    if (handle == INVALID_HANDLE_VALUE) { return std::unexpected("snapshot temporary file could not be created"); }
    bool complete = true;
    while (!contents.empty()) {
        DWORD written{};
        const auto chunk = static_cast<DWORD>(std::min<std::size_t>(contents.size(), 1024 * 1024));
        if (!WriteFile(handle, contents.data(), chunk, &written, nullptr) || written == 0) { complete = false; break; }
        contents.remove_prefix(written);
    }
    complete = complete && FlushFileBuffers(handle) != FALSE;
    if (!CloseHandle(handle)) { complete = false; }
    if (!complete || !MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        static_cast<void>(DeleteFileW(temporary.c_str()));
        return std::unexpected("snapshot write or atomic replacement failed");
    }
    return {};
}

} // namespace qvn::host
