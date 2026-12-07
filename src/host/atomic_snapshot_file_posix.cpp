#include "host/atomic_snapshot_file.hpp"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace qvn::host {

std::expected<void, std::string> AtomicSnapshotFile::replace(std::string_view contents) const
{
    static std::atomic_uint64_t sequence{0};
    std::filesystem::path temporary;
    int descriptor = -1;
    for (int attempt = 0; attempt < 16; ++attempt) {
        temporary = path_;
        temporary += ".tmp." + std::to_string(getpid()) + "." + std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
        descriptor = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (descriptor >= 0 || errno != EEXIST) { break; }
    }
    if (descriptor < 0) { return std::unexpected("snapshot temporary file could not be created"); }
    bool complete = true;
    while (!contents.empty()) {
        const auto written = write(descriptor, contents.data(), contents.size());
        if (written < 0 && errno == EINTR) { continue; }
        if (written <= 0) { complete = false; break; }
        contents.remove_prefix(static_cast<std::size_t>(written));
    }
    complete = complete && fsync(descriptor) == 0;
    if (close(descriptor) != 0) { complete = false; }
    if (!complete || rename(temporary.c_str(), path_.c_str()) != 0) {
        static_cast<void>(unlink(temporary.c_str()));
        return std::unexpected("snapshot write or atomic replacement failed");
    }
    const int directory = open(path_.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) { return std::unexpected("snapshot directory could not be opened for flush"); }
    const bool durable = fsync(directory) == 0;
    close(directory);
    if (!durable) { return std::unexpected("snapshot directory flush failed"); }
    return {};
}

} // namespace qvn::host
