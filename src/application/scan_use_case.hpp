#pragma once

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

#include "application/tuner.hpp"

namespace qvn::application {

/// @brief Reports one carrier a scan left behind, and why.
struct SkippedCarrier {
    /// @brief The carrier.
    MultiplexKey multiplex;
    /// @brief Why it gave no services.
    TunerError reason;
};

/// @brief Reports where a scan stands, for whoever draws it.
struct ScanProgress {
    /// @brief The carriers asked so far.
    std::size_t asked;
    /// @brief The carriers the scan will ask.
    std::size_t total;
    /// @brief The services found so far.
    std::size_t services;
};

/// @brief Pairs a numbered service with the multiplex that carries it.
struct ReceivedService {
    /// @brief The service and its number.
    NumberedService numbered;
    /// @brief The multiplex the service was read from, the first when several carry it.
    MultiplexKey multiplex;
};

/// @brief Holds what a scan found.
struct ScanReport {
    /// @brief The services, each with its one number and its multiplex, ordered by the number.
    std::vector<ReceivedService> services;
    /// @brief The carriers that gave nothing, in the order they were asked.
    std::vector<SkippedCarrier> skipped;
    /// @brief Whether the device left before the last carrier was asked.
    bool interrupted = false;
};

/// @brief Scans a list of carriers on one tuner and numbers what it finds.
class ScanUseCase final {
public:
    /// @brief The times a busy tuner is asked again before its carrier is skipped.
    static constexpr int busy_retries = 3;

    /// @brief Makes the use case.
    /// @param numbering The numbering applied to the services found.
    /// @param wait_while_busy Called before a busy tuner is asked again; it waits as long as the tuner needs.
    ScanUseCase(const ChannelNumbering& numbering, std::function<void()> wait_while_busy);

    /// @brief Scans the carriers in order.
    /// @param tuner The tuner to scan with.
    /// @param carriers The carriers to ask, none of them null.
    /// @param on_progress Called after each carrier; may be empty.
    /// @param stop Asked before each carrier; once it answers 	rue the carriers left are skipped as busy and the report is interrupted. May be empty.
    /// @return What was found. A carrier with no signal is skipped; a device that left ends the scan and
    /// is said so, with every remaining carrier listed as skipped.
    [[nodiscard]] ScanReport scan(Tuner& tuner, std::span<const domain::Multiplex* const> carriers,
        const std::function<void(const ScanProgress&)>& on_progress, const std::function<bool()>& stop = {}) const;

private:
    std::expected<std::vector<ScannedService>, TunerError> read(Tuner& tuner, const domain::Multiplex& carrier) const;

    const ChannelNumbering& numbering_;
    std::function<void()> wait_while_busy_;
};

} // namespace qvn::application