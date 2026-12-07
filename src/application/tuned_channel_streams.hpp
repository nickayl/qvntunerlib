#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "application/channel_streams.hpp"
#include "application/lineup.hpp"
#include "application/multiplex_sharing.hpp"
#include "application/multiplex_streams.hpp"
#include "application/reception.hpp"
#include "application/recording_leases.hpp"
#include "application/recording_lease_ids.hpp"

namespace qvn::application {

/// @brief Opens channels on shared tuners and holds priority recording claims.
/// @details It outlives every stream it opened.
class TunedChannelStreams final : public ChannelStreams, public RecordingLeases, public MultiplexStreams {
public:
    /// @brief The monotonic clock used for expiry of unstarted leases.
    using Clock = std::chrono::steady_clock;
    /// @brief Reads the monotonic clock.
    using Now = std::function<Clock::time_point()>;

    /// @brief Makes the opener of a line-up.
    /// @param lineup The channels that can be opened.
    /// @param sharing Who holds which tuner.
    /// @param factory What makes the stream of a tuner and the filter of a service.
    /// @param ids The cryptographic source of lease capabilities.
    /// @param viewer_backlog The bytes a reader may leave unread before it is cut off.
    /// @param now The clock that decides whether an unused claim expired.
    TunedChannelStreams(const Lineup& lineup, MultiplexSharing& sharing, ReceptionFactory& factory, RecordingLeaseIds& ids, std::size_t viewer_backlog,
        Now now = Clock::now);

    ~TunedChannelStreams() override;

    /// @inheritdoc
    [[nodiscard]] bool available() const noexcept override { return true; }

    /// @inheritdoc
    [[nodiscard]] std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t number) override;
    /// @inheritdoc
    [[nodiscard]] std::expected<MultiplexView, ChannelOpenError> open_multiplex(const domain::Multiplex& multiplex) override;
    /// @inheritdoc
    [[nodiscard]] std::expected<RecordingLease, ChannelOpenError> take(std::uint32_t channel) override;
    /// @inheritdoc
    [[nodiscard]] std::expected<void, ChannelOpenError> release(std::string_view id) override;
    /// @inheritdoc
    [[nodiscard]] std::vector<RecordingLease> list() override;
    /// @inheritdoc
    [[nodiscard]] std::expected<std::unique_ptr<ChannelStream>, ChannelOpenError> open(std::uint32_t number, std::string_view id) override;

private:
    class Reception;
    class Stream;
    struct Recording;
    using Recordings = std::map<std::string, std::shared_ptr<Recording>, std::less<>>;

    [[nodiscard]] std::expected<std::shared_ptr<Reception>, ChannelOpenError> receive(const domain::Multiplex& multiplex, std::size_t tuner);
    void stop_previous(std::size_t tuner, const MultiplexKey& key);
    [[nodiscard]] Recordings::iterator find_recording(std::string_view id);
    void release_recording(Recordings::iterator recording);
    void expire();
    void wake();
    void reap(std::stop_token stop);

    const Lineup& lineup_;
    MultiplexSharing& sharing_;
    ReceptionFactory& factory_;
    RecordingLeaseIds& ids_;
    std::size_t viewer_backlog_;
    Now now_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::size_t generation_ = 0;
    std::vector<std::weak_ptr<Reception>> receptions_;
    Recordings recordings_;
    std::jthread reaper_;
};

} // namespace qvn::application
