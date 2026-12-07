#include "host/sentry_sink_factory.hpp"

namespace qvn::host {

std::expected<spdlog::sink_ptr, std::string> SentrySinkFactory::open(std::string_view dsn, const std::filesystem::path&) const
{
    if (!dsn.empty()) { return std::unexpected("Sentry transport is not compiled in this build"); }
    return spdlog::sink_ptr{};
}

} // namespace qvn::host
