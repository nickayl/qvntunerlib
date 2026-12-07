#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include "domain/frequency.hpp"
#include "application/multiplex_key.hpp"
#include "domain/plp.hpp"

namespace qvn::application {

/// @brief Names why a multiplex could not be leased.
enum class LeaseError {
    /// @brief Every tuner is locked elsewhere and none may be taken.
    tuner_busy,
};

/// @brief Gets the stable code of a lease refusal.
/// @param error The refusal.
/// @return A lowercase, dot-separated code.
[[nodiscard]] constexpr std::string_view code_of(LeaseError error) noexcept
{
    switch (error) {
    case LeaseError::tuner_busy:
        return "tuner.busy";
    }
    return "tuner.unknown";
}

/// @brief Marks a lease taken to watch; a recording may take its tuner.
struct ViewerClaim {
    /// @brief Whether a lease of this claim outranks viewers.
    static constexpr bool outranks_viewers = false;
};

/// @brief Marks a lease taken to record; it is never taken away.
struct RecordingClaim {
    /// @brief Whether a lease of this claim outranks viewers.
    static constexpr bool outranks_viewers = true;
};

/// @brief Records one holder's share of a tuner.
struct TunerShare {
    /// @brief The zero-based index of the tuner.
    std::size_t tuner;
    /// @brief Whether the tuner was taken away for a recording.
    std::atomic<bool> revoked{false};
};

/// @brief Marks a lease taken to scan: a whole tuner with no multiplex; a recording may take it.
struct ScanClaim {
};

class MultiplexSharing;

/// @brief Holds one share of a tuner until it is destroyed.
/// @tparam Claim The purpose the share was taken for.
template <typename Claim>
class Lease final {
public:
    Lease(Lease&& other) noexcept : share_(std::move(other.share_)), owner_(other.owner_) {}
    Lease& operator=(Lease&& other) noexcept
    {
        if (this != &other) {
            release();
            share_ = std::move(other.share_);
            owner_ = other.owner_;
        }
        return *this;
    }
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    ~Lease() { release(); }

    /// @brief Gets the tuner the share is on.
    /// @return The zero-based index of the tuner.
    [[nodiscard]] std::size_t tuner() const noexcept { return share_->tuner; }

    /// @brief Determines whether the tuner was taken for a recording.
    /// @return `true` if the holder must stop reading; otherwise, `false`.
    [[nodiscard]] bool revoked() const noexcept { return share_->revoked.load(); }

private:
    friend class MultiplexSharing;

    Lease(MultiplexSharing& owner, std::shared_ptr<TunerShare> share) noexcept : share_(std::move(share)), owner_(&owner) {}

    void release() noexcept;

    std::shared_ptr<TunerShare> share_;
    MultiplexSharing* owner_;
};

/// @brief Shares the tuners of a machine: one lock per multiplex, recordings before viewers.
class MultiplexSharing final {
public:
    /// @brief Makes the sharing of a number of tuners.
    /// @param tuners The number of tuners; zero leases nothing.
    /// @param scan_release_wait How long a recording waits for a revoked scan to close.
    MultiplexSharing(std::size_t tuners, std::chrono::milliseconds scan_release_wait);

    /// @brief Leases a share of a tuner locked, or to be locked, to a multiplex.
    /// @tparam Claim The purpose of the lease.
    /// @param multiplex The multiplex to read.
    /// @return The lease, or `LeaseError::tuner_busy` when no tuner is free or may be taken.
    template <typename Claim>
    [[nodiscard]] std::expected<Lease<Claim>, LeaseError> lease(const MultiplexKey& multiplex)
    {
        auto share = take(multiplex, Claim::outranks_viewers);
        if (!share) {
            return std::unexpected(share.error());
        }
        return Lease<Claim>(*this, std::move(*share));
    }

    /// @brief Determines whether a recording is the last holder of its tuner.
    /// @param lease The recording lease.
    /// @return True when releasing it would free the tuner.
    [[nodiscard]] bool last(const Lease<RecordingClaim>& lease) const;

    /// @brief Gets the multiplex a tuner is locked to.
    /// @param tuner The zero-based index of the tuner.
    /// @return The multiplex, or none while the tuner is free.
    [[nodiscard]] std::optional<MultiplexKey> locked_to(std::size_t tuner) const;

    /// @brief Takes a tuner nobody holds, for a scan that tunes it as it likes.
    /// @return The lease, or <see cref="LeaseError::tuner_busy"/> when every tuner is held.
    [[nodiscard]] std::expected<Lease<ScanClaim>, LeaseError> reserve()
    {
        auto share = take_whole();
        if (!share) {
            return std::unexpected(share.error());
        }
        return Lease<ScanClaim>(*this, std::move(*share));
    }

private:
    template <typename Claim>
    friend class Lease;

    struct Holder {
        std::shared_ptr<TunerShare> share;
        bool recording;
    };

    struct Slot {
        std::optional<MultiplexKey> multiplex;
        std::vector<Holder> holders;
        bool reserved = false;
        bool handoff = false;
    };

    std::expected<std::shared_ptr<TunerShare>, LeaseError> take(const MultiplexKey& multiplex, bool recording);

    std::expected<std::shared_ptr<TunerShare>, LeaseError> take_whole();
    void release(const TunerShare& share) noexcept;

    mutable std::mutex mutex_;
    std::condition_variable released_;
    std::vector<Slot> slots_;
    std::chrono::milliseconds scan_release_wait_;
};

template <typename Claim>
void Lease<Claim>::release() noexcept
{
    if (share_) {
        owner_->release(*share_);
        share_.reset();
    }
}
} // namespace qvn::application
