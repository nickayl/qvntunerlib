#pragma once

#include <algorithm>
#include <chrono>
#include <concepts>
#include <memory>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "adapters/packetinput/packet_batch.hpp"
#include "application/multiplex_decoding.hpp"
#include "application/signal_board.hpp"
#include "application/tuner_backend.hpp"

namespace qvn::adapters {

/// @brief A transport session reads bytes and status from a tuned carrier.
template <typename S>
concept PacketInputSession = std::constructible_from<S, std::string, std::size_t, std::chrono::milliseconds> &&
    requires(S session, const domain::Multiplex& multiplex) {
        { session.start(multiplex) } -> std::same_as<std::expected<void, application::TunerError>>;
        { session.stop() } -> std::same_as<void>;
        { session.packets() } -> std::same_as<std::span<const std::uint8_t>>;
        { session.signal() } -> std::same_as<std::expected<application::SignalReading, application::TunerError>>;
    };

/// @brief Bounds the work and polling of a transport session.
struct PacketInputTiming {
    /// @brief The longest interval for collecting service tables.
    std::chrono::milliseconds scan_window{4000};
    /// @brief The interval between attempts to decode service tables.
    std::chrono::milliseconds decode_interval{250};
    /// @brief The interval between signal readings.
    std::chrono::milliseconds signal_interval{1000};
    /// @brief Pause after an empty or invalid batch.
    std::chrono::milliseconds idle_pause{10};
};

/// @brief Scans through a transport session and the shared multiplex decoder.
/// @tparam Session The concrete transport.
template <PacketInputSession Session>
class PacketInputTuner final : public application::Tuner {
public:
    /// @brief Makes the scan tuner.
    /// @param request The source and decoder.
    /// @param index The tuner index.
    /// @param timing The collection and polling intervals.
    PacketInputTuner(const application::BackendRequest& request, std::size_t index, PacketInputTiming timing = {})
        : session_(request.source, index, request.lock_wait), decoder_(request.decoding), timing_(timing) {}

    /// @inheritdoc
    [[nodiscard]] std::expected<void, application::TunerError> tune(const domain::Multiplex& multiplex) override
    {
        if (!decoder_) {
            return std::unexpected(application::TunerError::failed);
        }
        tuned_ = false;
        const auto result = session_.start(multiplex);
        tuned_ = result.has_value();
        return result;
    }

    /// @inheritdoc
    [[nodiscard]] std::expected<std::vector<application::ScannedService>, application::TunerError> read_services() override
    {
        if (!tuned_) {
            return std::unexpected(application::TunerError::failed);
        }
        constexpr auto max_bytes = PacketBatch::packet_size * 100'000;
        using Clock = std::chrono::steady_clock;
        const auto until = Clock::now() + timing_.scan_window;
        auto next_decode = Clock::now() + timing_.decode_interval;
        std::vector<std::uint8_t> bytes;
        std::size_t dropped = 0;
        std::expected<std::vector<application::ScannedService>, application::TunerError> result =
            std::unexpected(application::TunerError::no_signal);
        while (Clock::now() < until && bytes.size() < max_bytes) {
            const auto batch = session_.packets();
            if (!PacketBatch().aligned(batch)) {
                ++dropped;
                std::this_thread::sleep_for(timing_.idle_pause);
            } else if (batch.empty()) {
                std::this_thread::sleep_for(timing_.idle_pause);
            } else {
                const auto count = std::min(batch.size(), max_bytes - bytes.size());
                bytes.insert(bytes.end(), batch.begin(), batch.begin() + static_cast<std::ptrdiff_t>(count));
            }
            if (!bytes.empty() && (Clock::now() >= next_decode || bytes.size() == max_bytes)) {
                result = decoder_->services(bytes);
                if (result && !result->empty()) {
                    break;
                }
                next_decode = Clock::now() + timing_.decode_interval;
            }
        }
        if (!bytes.empty() && (!result || result->empty())) {
            result = decoder_->services(bytes);
        }
        const auto signal = session_.signal();
        session_.stop();
        tuned_ = false;
        if (dropped != 0) {
            SPDLOG_LOGGER_DEBUG(spdlog::default_logger(), "Discarded {} invalid packet batches during scan.", dropped);
        }
        if (!signal) {
            return std::unexpected(signal.error());
        }
        return result;
    }

private:
    Session session_;
    std::shared_ptr<const application::MultiplexDecoding> decoder_;
    PacketInputTiming timing_;
    bool tuned_ = false;
};

/// @brief Publishes transport packets and guide readings from one concrete transport.
/// @tparam Session The concrete transport.
template <PacketInputSession Session>
class PacketInputStream final : public application::MultiplexStream {
public:
    /// @brief Makes a receiver without opening it.
    /// @param request The source and decoder.
    /// @param index The tuner index.
    /// @param packets The destination of the packets.
    /// @param events The guide store.
    /// @param signal The signal board.
    /// @param timing The polling intervals.
    PacketInputStream(const application::BackendRequest& request, std::size_t index, application::PacketFanOut& packets,
        application::GuideStore& events, application::SignalBoard& signal, PacketInputTiming timing = {})
        : session_(request.source, index, request.lock_wait), index_(index), packets_(packets), signal_(signal),
          reader_(request.decoding ? request.decoding->events(events) : nullptr), timing_(timing) {}

    ~PacketInputStream() override { stop(); }

    /// @inheritdoc
    [[nodiscard]] std::expected<void, application::TunerError> start(const domain::Multiplex& multiplex) override
    {
        if (!reader_ || worker_.joinable() || ended_) {
            return std::unexpected(application::TunerError::failed);
        }
        if (const auto started = session_.start(multiplex); !started) {
            return started;
        }
        ended_ = true;
        worker_ = std::jthread([this](std::stop_token stop) { receive(stop); });
        return {};
    }

    /// @inheritdoc
    void stop() override
    {
        if (worker_.joinable()) {
            worker_.request_stop();
            worker_.join();
        }
    }

private:
    void receive(std::stop_token stop)
    {
        auto next_signal = std::chrono::steady_clock::now();
        unsigned failed_readings = 0;
        std::size_t dropped = 0;
        while (!stop.stop_requested()) {
            if (std::chrono::steady_clock::now() >= next_signal) {
                const auto reading = session_.signal();
                if (!reading || !reading->locked) {
                    if (++failed_readings == 3) {
                        SPDLOG_LOGGER_WARN(spdlog::default_logger(), "The packet source lost lock or stopped answering.");
                        break;
                    }
                } else {
                    failed_readings = 0;
                    signal_.publish(index_, *reading);
                }
                next_signal = std::chrono::steady_clock::now() + timing_.signal_interval;
            }
            const auto batch = session_.packets();
            if (!batch.empty() && PacketBatch().aligned(batch)) {
                reader_->read(batch);
                packets_.publish(batch);
            } else {
                dropped += !batch.empty() ? 1 : 0;
                std::this_thread::sleep_for(timing_.idle_pause);
            }
        }
        if (dropped != 0) {
            SPDLOG_LOGGER_DEBUG(spdlog::default_logger(), "Discarded {} invalid packet batches during reception.", dropped);
        }
        session_.stop();
        signal_.clear(index_);
        packets_.close();
    }

    Session session_;
    std::size_t index_;
    application::PacketFanOut& packets_;
    application::SignalBoard& signal_;
    std::unique_ptr<application::EventReading> reader_;
    PacketInputTiming timing_;
    std::jthread worker_;
    bool ended_ = false;
};

/// @brief Makes a stream and delegates service filtering to the shared decoder.
/// @tparam Session The concrete transport.
template <PacketInputSession Session>
class PacketInputReception final : public application::ReceptionFactory {
public:
    /// @brief Initializes the factory.
    /// @param request The source and decoder.
    /// @param events The guide store.
    /// @param signal The signal board.
    PacketInputReception(application::BackendRequest request, application::GuideStore& events, application::SignalBoard& signal)
        : request_(std::move(request)), events_(events), signal_(signal) {}

    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::MultiplexStream> stream(std::size_t tuner, application::PacketFanOut& packets) override
    {
        return std::make_unique<PacketInputStream<Session>>(request_, tuner, packets, events_, signal_);
    }

    /// @inheritdoc
    [[nodiscard]] std::unique_ptr<application::ServiceFilter> filter(domain::ServiceId service) override
    {
        if (!request_.decoding) {
            throw std::logic_error("The packet input has no multiplex decoder.");
        }
        auto filter = request_.decoding->filter(service);
        if (!filter) {
            throw std::logic_error("The multiplex decoder returned no filter.");
        }
        return filter;
    }

private:
    application::BackendRequest request_;
    application::GuideStore& events_;
    application::SignalBoard& signal_;
};

} // namespace qvn::adapters
