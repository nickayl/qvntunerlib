#include "host/backend_catalogue.hpp"

#include <utility>

namespace qvn::host {

bool BackendCatalogue::add(std::string name, Maker maker)
{
    return makers_.try_emplace(std::move(name), std::move(maker)).second;
}

std::expected<std::unique_ptr<application::TunerBackend>, std::string> BackendCatalogue::make(std::string_view name,
    application::BackendRequest request) const
{
    const auto maker = makers_.find(name);
    if (maker == makers_.end()) {
        std::string held;
        for (const std::string& each : names()) {
            held += (held.empty() ? "" : ", ") + each;
        }
        return std::unexpected("unknown backend: " + std::string(name) + " (this build holds: " + held + ")");
    }
    return maker->second(std::move(request));
}

std::vector<std::string> BackendCatalogue::names() const
{
    std::vector<std::string> held;
    for (const auto& [name, maker] : makers_) {
        held.push_back(name);
    }
    return held;
}

} // namespace qvn::host