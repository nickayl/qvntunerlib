#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>

namespace qvn::adapters {

/// @brief Limits a bridge diagnostic to known non-sensitive messages for the host log.
class NativeDiagnosticText final {
public:
    /// @brief Copies a diagnostic through a resolved C ABI operation.
    /// @tparam Read The callable that copies into a caller-owned buffer.
    /// @param copy The diagnostic copy operation.
    /// @return The safe diagnostic.
    template<typename Read>
        requires std::invocable<Read, char*, std::uint64_t>
    [[nodiscard]] std::string read(Read&& copy) const
    {
        std::array<char, 256> bytes{};
        const auto size = copy(bytes.data(), bytes.size());
        if (size == 0) { return "bridge.no_diagnostic"; }
        if (size > bytes.size()) { return "bridge.invalid_diagnostic"; }
        return std::string(safe({bytes.data(), static_cast<std::size_t>(size)}));
    }

    /// @brief Reads the bounded diagnostic without exposing addresses, capability strings or paths.
    [[nodiscard]] std::string_view safe(std::string_view text) const noexcept
    {
        constexpr std::array known{
            std::string_view("bridge.invalid_request"), std::string_view("bridge.unknown_failure"),
            std::string_view("bridge.invalid_batch"), std::string_view("bridge.internal_failure"),
            std::string_view("bridge.viewer_creation_failed"), std::string_view("bridge.invalid_handle"),
            std::string_view("tuner.busy"), std::string_view("tuner.no_signal"), std::string_view("tuner.gone"),
            std::string_view("tuner.failed"), std::string_view("tuner.plp_required"), std::string_view("tuner.plp_unsupported"),
            std::string_view("frontend.bind_failed"), std::string_view("frontend.already_started"), std::string_view("frequency"),
            std::string_view("pipe"), std::string_view("terrestrial parameters"), std::string_view("symbol rate"),
            std::string_view("satellite parameters"), std::string_view("polarisation"), std::string_view("delivery"), std::string_view("text"), std::string_view("packets"),
            std::string_view("callback"), std::string_view("carrier"), std::string_view("inventory request"),
            std::string_view("tuner.invalid_request"), std::string_view("tuner.unknown")};
        return std::ranges::find(known, text) != known.end() ? text : "bridge.foreign_diagnostic";
    }
};


} // namespace qvn::adapters
