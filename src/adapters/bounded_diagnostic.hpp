#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

namespace qvn::adapters {

/// @brief Retains a bounded diagnostic without allocating memory.
/// @tparam N The maximum byte count.
template<std::size_t N>
    requires (N > 0)
class BoundedDiagnostic final {
public:
    /// @brief Clears the diagnostic.
    void clear() noexcept { set({}); }

    /// @brief Copies the first N bytes.
    /// @param text The diagnostic.
    void set(std::string_view text) noexcept
    {
        const std::scoped_lock lock(mutex_);
        size_ = (std::min)(bytes_.size(), text.size());
        if (size_ < text.size()) {
            while (size_ != 0 && (static_cast<unsigned char>(text[size_]) & 0xc0u) == 0x80u) {
                --size_;
            }
        }
        if (size_ != 0) {
            std::copy_n(text.data(), size_, bytes_.data());
        }
    }

    /// @brief Copies bounded text into caller-owned memory.
    /// @param destination The buffer, or null to query the length.
    /// @param capacity The buffer byte count.
    /// @return The copied or required byte count.
    [[nodiscard]] std::uint64_t copy(char* destination, std::uint64_t capacity) const noexcept
    {
        const std::scoped_lock lock(mutex_);
        if (!destination || capacity == 0) {
            return size_;
        }
        const auto count = (std::min)(capacity, static_cast<std::uint64_t>(size_));
        std::copy_n(bytes_.data(), static_cast<std::size_t>(count), destination);
        return count;
    }

    /// @brief Borrows the text until the next mutation; calls must be serialized.
    /// @return The bounded diagnostic.
    [[nodiscard]] std::string_view view() const noexcept
    {
        const std::scoped_lock lock(mutex_);
        return {bytes_.data(), size_};
    }

private:
    mutable std::mutex mutex_;
    std::array<char, N> bytes_{};
    std::size_t size_ = 0;
};

} // namespace qvn::adapters
