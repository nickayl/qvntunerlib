#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <vector>

#include "application/channel_streams.hpp"
#include "application/device_inventory.hpp"
#include "application/guide_source.hpp"
#include "application/lineup_source.hpp"
#include "application/recording_leases.hpp"
#include "application/scan_control.hpp"
#include "application/signal_board.hpp"

namespace qvn::delivery::testing {

inline constexpr std::string_view lease_id = "0123456789abcdef0123456789abcdef";
inline constexpr std::string_view token = "fuzz-only-token!";

class Guide final : public application::GuideSource {
public:
    std::string document() const override { return "<tv/>"; }
};

class Lineup final : public application::LineupSource {
public:
    std::vector<application::NumberedService> services() const override
    {
        return {{{1, 1, domain::ServiceId(1), std::nullopt, "A & \"B\""}, 1}};
    }
    application::LineupOrigin origin() const override { return application::LineupOrigin::scanned; }
};

class Scans final : public application::ScanControl {
public:
    std::expected<void, application::ScanStartError> start() override
    {
        return std::unexpected(application::ScanStartError::tuner_busy);
    }
    void request_stop() noexcept override {}
    application::ScanStatus status() const override { return {}; }
};

class Devices final : public application::DeviceInventory {
public:
    std::expected<std::vector<application::TunerDevice>, application::TunerError> list() const override { return std::vector<application::TunerDevice>{{"Fake", "", {"DVB-T"}}}; }
};

class Packet final : public application::ChannelStream {
public:
    std::expected<std::vector<std::uint8_t>, application::StreamEnd> read(std::chrono::milliseconds) override
    {
        if (sent_) {
            return std::unexpected(application::StreamEnd::source_ended);
        }
        sent_ = true;
        return std::vector<std::uint8_t>(188, 0x47);
    }
private:
    bool sent_ = false;
};

class Viewers final : public application::ChannelStreams {
public:
    std::expected<std::unique_ptr<application::ChannelStream>, application::ChannelOpenError> open(std::uint32_t channel) override
    {
        if (channel != 1) {
            return std::unexpected(application::ChannelOpenError::unknown_channel);
        }
        return std::make_unique<Packet>();
    }
};

class Recordings final : public application::RecordingLeases {
public:
    bool available() const noexcept override { return true; }
    std::expected<application::RecordingLease, application::ChannelOpenError> take(std::uint32_t channel) override
    {
        if (channel != 1) {
            return std::unexpected(application::ChannelOpenError::unknown_channel);
        }
        return application::RecordingLease{std::string(lease_id), channel, 0};
    }
    std::expected<void, application::ChannelOpenError> release(std::string_view) override { return {}; }
    std::vector<application::RecordingLease> list() override { return {{std::string(lease_id), 1, 0}}; }
    std::expected<std::unique_ptr<application::ChannelStream>, application::ChannelOpenError> open(std::uint32_t channel, std::string_view id) override
    {
        if (id != lease_id) {
            return std::unexpected(application::ChannelOpenError::lease_unknown);
        }
        if (channel != 1) {
            return std::unexpected(application::ChannelOpenError::lease_channel_mismatch);
        }
        return std::make_unique<Packet>();
    }
};

} // namespace qvn::delivery::testing
