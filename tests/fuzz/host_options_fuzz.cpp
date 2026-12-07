// Any command line: the input split at zero bytes into arguments.
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "host/host_options.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    std::string_view line(reinterpret_cast<const char*>(data), size);
    std::vector<std::string_view> arguments;
    while (!line.empty()) {
        const std::size_t end = line.find('\0');
        arguments.push_back(line.substr(0, end));
        line.remove_prefix(end == std::string_view::npos ? line.size() : end + 1);
    }
    static_cast<void>(qvn::host::HostOptionsReader().read(arguments));
    return 0;
}