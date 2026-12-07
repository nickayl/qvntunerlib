#pragma once

#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "application/tuner_backend.hpp"

namespace qvn::host {

/// @brief Names the ways of receiving this build holds and makes the one asked for.
class BackendCatalogue final {
public:
    /// @brief Makes a backend from what it is told.
    using Maker = std::function<std::unique_ptr<application::TunerBackend>(application::BackendRequest)>;

    /// @brief Initializes a catalogue with no backend.
    BackendCatalogue() = default;

    /// @brief Adds a backend under its name.
    /// @param name The name a command line asks it by.
    /// @param maker Makes it.
    /// @return `true` if the name was free; `false` if a backend already holds it, which is left as it was.
    bool add(std::string name, Maker maker);

    /// @brief Makes the backend of a name.
    /// @param name The name.
    /// @param request What the backend is told.
    /// @return The backend, or a sentence naming the unknown name and the names held.
    [[nodiscard]] std::expected<std::unique_ptr<application::TunerBackend>, std::string> make(std::string_view name,
        application::BackendRequest request) const;

    /// @brief Gets the names held.
    /// @return The names, in alphabetical order.
    [[nodiscard]] std::vector<std::string> names() const;

private:
    std::map<std::string, Maker, std::less<>> makers_;
};

/// @brief Fills a catalogue with every backend built into this program.
class BuiltInBackends final {
public:
    /// @brief Adds the backends.
    /// @param catalogue The catalogue to fill.
    /// @return Whether a decoder is available, or why composition failed.
    [[nodiscard]] std::expected<bool, std::string> add_to(BackendCatalogue& catalogue) const;

    /// @brief Opens the compiled runtime roles without accessing a tuner.
    /// @return Success, or a named runtime refusal.
    [[nodiscard]] std::expected<void, std::string> verify_runtime() const;
};

} // namespace qvn::host
