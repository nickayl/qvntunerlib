#pragma once

#include <algorithm>
#include <chrono>
#include <concepts>
#include <memory>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "adapters/packetinput/packet_batch.hpp"
#include "application/multiplex_decoding.hpp"
#include "application/signal_board.hpp"
#include "application/tuner_backend.hpp"

namespace qvn::adapters {

/// @brief A transport session reads bytes and status from a tuned carrier.
template <typename S>
concept PacketInputSession = requires(S session, const domain::Multiplex& multiplex) {
    { session.start(multiplex) } -> std::same_as<std::expected<void, application::TunerError>>;
    { session.stop() } -> std::same_as<void>;
    { session.packets() } -> std::same_as<std::span<const std::uint8_t>>;
    { session.signal() } -> std::same_as<std::expected<application::SignalReading, application::TunerError>>;
};

/// @brief Scans through a transport session and the shared multiplex decoder.
/// @tparam Session The concrete transport.
template <PacketInputSession Session>
class PacketInputTuner final : public application::Tuner {
public:
    /// @brief Makes the scan tuner.
    /// @param request The source and decoder.
    /// @param index The tuner index.
    PacketInputTuner(const application::BackendRequest& request, std::size_t index)
        : session_(request.source, index, request.lock_wait), decoder_(request.decoding) {}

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
        constexpr auto max_bytes = PacketBatch::packet_size * 400'000;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        std::vector<std::uint8_t> bytes;
        while (std::chrono::steady_clock::now() < until && bytes.size() < max_bytes) {
            const auto batch = session_.packets();
            if (!PacketBatch().aligned(batch)) {
                continue;
            }
            const auto count = std::min(batch.size(), max_bytes - bytes.size());
            bytes.insert(bytes.end(), batch.begin(), batch.begin() + static_cast<std::ptrdiff_t>(count));
            if (batch.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        const auto signal = session_.signal();
        session_.stop();
        tuned_ = false;
        if (!signal) {
            return std::unexpected(signal.error());
        }
        return decoder_->services(bytes);
    }

private:
    Session session_;
    std::shared_ptr<const application::MultiplexDecoding> decoder_;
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
    PacketInputStream(const application::BackendRequest& request, std::size_t index, application::PacketFanOut& packets,
        application::GuideStore& events, application::SignalBoard& signal)
        : session_(request.source, index, request.lock_wait), index_(index), packets_(packets), signal_(signal),
          reader_(request.decoding ? request.decoding->events(events) : nullptr) {}

    ~PacketInputStream() override { stop(); }

    /// @inheritdoc
    [[nodiscard]] std::expected<void, application::TunerError> start(const domain::Multiplex& multiplex) override
    {
        if (!reader_ || worker_.joinable()) {
            return std::unexpected(application::TunerError::failed);
        }
        if (const auto started = session_.start(multiplex); !started) {
            return started;
        }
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
        while (!stop.stop_requested()) {
            if (std::chrono::steady_clock::now() >= next_signal) {
                const auto reading = session_.signal();
                if (!reading) {
                    break;
                }
                signal_.publish(index_, *reading);
                next_signal = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            }
            const auto batch = session_.packets();
            if (!batch.empty() && PacketBatch().aligned(batch)) {
                reader_->read(batch);
                packets_.publish(batch);
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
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
    std::jthread worker_;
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
        return request_.decoding ? request_.decoding->filter(service) : nullptr;
    }

private:
    application::BackendRequest request_;
    application::GuideStore& events_;
    application::SignalBoard& signal_;
};

} // namespace qvn::adapters
