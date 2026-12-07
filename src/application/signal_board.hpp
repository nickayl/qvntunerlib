#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <mutex>
#include <vector>

namespace qvn::application {

/// @brief Names the unit a tuner states a measure in.
enum class SignalUnit {
    /// @brief A number whose meaning is the driver's own.
    counter,
    /// @brief A share from 0 to 100.
    percent,
    /// @brief Thousandths of a decibel.
    millidecibel,
};

/// @brief Gets the stable code of a unit.
/// @param unit The unit.
/// @return The code.
[[nodiscard]] constexpr std::string_view code_of(SignalUnit unit) noexcept
{
    switch (unit) {
    case SignalUnit::counter:
        return "counter";
    case SignalUnit::percent:
        return "percent";
    case SignalUnit::millidecibel:
        return "millidecibel";
    }
    return "unknown";
}

/// @brief Holds one measure of a tuner.
struct SignalMeasure {
    /// @brief The value.
    long long value;
    /// @brief Its unit.
    SignalUnit unit;
};

/// @brief Describes what a tuner receives at one moment.
struct SignalReading {
    /// @brief Whether the tuner is locked to its carrier.
    bool locked = false;
    /// @brief The strength, when the driver states it.
    std::optional<SignalMeasure> strength;
    /// @brief The signal to noise ratio, when the driver states it.
    std::optional<SignalMeasure> noise_ratio;
    /// @brief The driver-reported fraction of successfully extracted data, when available.
    std::optional<SignalMeasure> quality{};
};

/// @brief Reads the signal state of a set of tuners without changing it.
class SignalReadings {
public:
    virtual ~SignalReadings() = default;
    /// @brief Gets the number of tuners.
    /// @return The count.
    [[nodiscard]] virtual std::size_t tuners() const noexcept = 0;
    /// @brief Gets the last reading for a tuner.
    /// @param tuner The zero-based index.
    /// @return The reading, or none when unavailable or out of range.
    [[nodiscard]] virtual std::optional<SignalReading> read(std::size_t tuner) const = 0;
protected:
    SignalReadings() = default;
};

/// @brief Keeps the last reading of each tuner that is open, for any number of threads.
class SignalBoard final : public SignalReadings {
public:
    /// @brief Initializes a board of tuners with no reading.
    /// @param tuners The number of tuners.
    explicit SignalBoard(std::size_t tuners) : readings_(tuners) {}

    /// @brief Gets the number of tuners.
    /// @return The number of tuners.
    [[nodiscard]] std::size_t tuners() const noexcept override { return readings_.size(); }

    /// @brief Keeps a reading.
    /// @param tuner The zero-based index of the tuner; an index past the last is ignored.
    /// @param reading The reading.
    void publish(std::size_t tuner, const SignalReading& reading)
    {
        const std::scoped_lock lock(mutex_);
        if (tuner < readings_.size()) {
            readings_[tuner] = reading;
        }
    }

    /// @brief Forgets the reading of a tuner that was closed.
    /// @param tuner The zero-based index of the tuner; an index past the last is ignored.
    void clear(std::size_t tuner)
    {
        const std::scoped_lock lock(mutex_);
        if (tuner < readings_.size()) {
            readings_[tuner].reset();
        }
    }

    /// @brief Gets the last reading of a tuner.
    /// @param tuner The zero-based index of the tuner.
    /// @return The reading; nothing when the tuner is closed or the index is past the last.
    [[nodiscard]] std::optional<SignalReading> read(std::size_t tuner) const override
    {
        const std::scoped_lock lock(mutex_);
        return tuner < readings_.size() ? readings_[tuner] : std::nullopt;
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::optional<SignalReading>> readings_;
};

} // namespace qvn::application
