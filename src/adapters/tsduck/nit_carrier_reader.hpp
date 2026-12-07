#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <vector>

#include "application/tuner.hpp"
#include "domain/multiplex.hpp"
#include "tsTransportStreamId.h"

namespace ts { class DuckContext; class NIT; class TSScanner; class Tuner; }

namespace qvn::adapters {

/// @brief A delivery-descriptor scan of the current transport's network.
struct NitCarriers {
    /// @brief Additional exact carriers announced by the network.
    std::vector<std::shared_ptr<const domain::Multiplex>> carriers;
    /// @brief The current transport is announced as DVB-T2.
    bool current_t2 = false;
    /// @brief Its physical carrier and T2 system announce more than one distinct pipe.
    bool multiple_pipes = false;
    /// @brief The unique pipe associated with the actual transport identity, if distinguishable.
    std::optional<domain::Plp> current_pipe;
};

/// @brief Reads delivery descriptors, excluding invalid frequencies and unknown modulation parameters.
class NitCarrierReader final {
public:
    /// @brief Decodes a valid NIT using the currently requested carrier as the local fallback.
    /// @param duck The decoder context.
    /// @param nit The network table.
    /// @param current The requested carrier, used only for the current transport's frequency fallback.
    /// @param transport The current transport identity, when the SDT identifies it.
    [[nodiscard]] NitCarriers read(ts::DuckContext& duck, const ts::NIT& nit,
        const domain::Multiplex& current, std::optional<ts::TransportStreamId> transport) const;

    /// @brief Reads the NIT and actual SDT identity collected by one table scanner.
    [[nodiscard]] NitCarriers read(ts::DuckContext& duck, const ts::TSScanner& scanner,
        const domain::Multiplex& current) const;

    /// @brief Reads NIT/SDT from an already-running stream without changing its lifecycle.
    [[nodiscard]] NitCarriers read_live(ts::DuckContext& duck, ts::Tuner& tuner,
        const domain::Multiplex& current, std::chrono::milliseconds timeout) const;
};

/// @brief Verifies a requested pipe against the announced actual transport.
/// @param selected The requested pipe, if any.
/// @param announced The network evidence.
/// @param require_confirmation Whether an unreported selected pipe is a refusal.
[[nodiscard]] std::expected<void, application::TunerError> verify_pipe(std::optional<domain::Plp> selected,
    const NitCarriers& announced, bool require_confirmation);

} // namespace qvn::adapters
