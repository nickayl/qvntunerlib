#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "domain/service_id.hpp"

namespace qvn::adapters {

/// @brief Cuts one service out of the packets of its multiplex.
/// @details What passes is a transport stream of one program: a table of programmes naming the service
/// alone, its map table, and the streams that table lists at the moment, its clock included.
class TsduckServiceFilter final {
public:
    /// @brief Makes the filter of one service.
    /// @param service The service to keep.
    explicit TsduckServiceFilter(domain::ServiceId service);

    ~TsduckServiceFilter();
    TsduckServiceFilter(const TsduckServiceFilter&) = delete;
    TsduckServiceFilter& operator=(const TsduckServiceFilter&) = delete;

    /// @brief Reads packets of the multiplex and appends those of the service.
    /// @param packets Whole packets of 188 bytes; trailing bytes short of a packet are ignored, and so is a
    /// packet without its sync byte.
    /// @param kept Where the packets of the service are appended. Nothing is kept before the tables of the
    /// multiplex have named the service and its streams.
    void filter(std::span<const std::uint8_t> packets, std::vector<std::uint8_t>& kept);

    /// @brief Determines whether the multiplex has named the service so far.
    /// @return `true` if its table of programmes lists the service; otherwise, `false`.
    [[nodiscard]] bool found() const noexcept;

private:
    class Tables;

    std::unique_ptr<Tables> tables_;
};

} // namespace qvn::adapters