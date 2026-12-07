#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

namespace qvn::application {

/// @brief Names why a reader got no more bytes of a stream.
enum class StreamEnd {
    /// @brief The source ended: the channel is lost.
    source_ended,
    /// @brief The reader fell behind by more than its buffer and was cut off.
    too_slow,
    /// @brief Nothing arrived within the wait; the stream is still open.
    idle,
};

/// @brief Gets the stable code of a stream end.
/// @param end The end.
/// @return A lowercase, dot-separated code.
[[nodiscard]] constexpr std::string_view code_of(StreamEnd end) noexcept
{
    switch (end) {
    case StreamEnd::source_ended:
        return "stream.source_ended";
    case StreamEnd::too_slow:
        return "stream.too_slow";
    case StreamEnd::idle:
        return "stream.idle";
    }
    return "stream.unknown";
}

/// @brief Hands the bytes of one source to any number of readers, none of which can hold it back.
class PacketFanOut final {
public:
    /// @brief Holds the bytes one reader has not taken yet.
    class Reader final {
    public:
        /// @brief Takes everything that arrived since the last read, waiting when nothing did.
        /// @param wait The longest wait.
        /// @return The bytes, in the order they were published, or why none came. Bytes published before
        /// the source ended are handed out before the end is.
        [[nodiscard]] std::expected<std::vector<std::uint8_t>, StreamEnd> read(std::chrono::milliseconds wait);

    private:
        friend class PacketFanOut;

        std::mutex mutex_;
        std::condition_variable arrived_;
        std::vector<std::uint8_t> pending_;
        bool cut_off_ = false;
        bool ended_ = false;
    };

    /// @brief Makes a fan-out.
    /// @param reader_capacity The bytes a reader may leave unread before it is cut off.
    explicit PacketFanOut(std::size_t reader_capacity);

    /// @brief Adds a reader that receives what is published from now on.
    /// @return The reader; dropping it removes it. A reader added after the source ended reads the end.
    [[nodiscard]] std::shared_ptr<Reader> subscribe();

    /// @brief Hands bytes to every reader; never waits for one.
    /// @param bytes The bytes; a reader whose unread bytes would pass its capacity is cut off instead.
    void publish(std::span<const std::uint8_t> bytes);

    /// @brief Tells every reader the source ended; later publications are dropped.
    void close();

    /// @brief Gets the readers still attached and not cut off.
    /// @return Their number.
    [[nodiscard]] std::size_t readers();

private:
    std::size_t reader_capacity_;
    std::mutex mutex_;
    std::vector<std::weak_ptr<Reader>> readers_;
    bool closed_ = false;
};

} // namespace qvn::application