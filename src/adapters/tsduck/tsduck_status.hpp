#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

#include "adapters/bda/bda_vendor_extensions.hpp"
#include "adapters/native_status_map.hpp"
#include "adapters/tsduck/tsduck_c.h"
#include "application/tuner.hpp"

namespace qvn::adapters {

/// @brief Converts TSDuck ABI status and notice codes to application roles.
class TsduckStatus final {
    using WireStatus = decltype(QVN_TD_OK);
    using WireNotice = decltype(QVN_TD_NOTICE_BDA_UNKNOWN);
    using Error = application::TunerError;
    static constexpr std::array errors{
        std::pair{Error::busy, QVN_TD_BUSY}, std::pair{Error::no_signal, QVN_TD_NO_SIGNAL},
        std::pair{Error::gone, QVN_TD_GONE}, std::pair{Error::failed, QVN_TD_FAILED},
        std::pair{Error::plp_required, QVN_TD_PLP_REQUIRED}, std::pair{Error::plp_unsupported, QVN_TD_PLP_UNSUPPORTED},
        std::pair{Error::failed, QVN_TD_INVALID_REQUEST},
    };
    static constexpr std::array notices{
        std::pair{BdaNotice::unknown_device, QVN_TD_NOTICE_BDA_UNKNOWN},
        std::pair{BdaNotice::uncalibrated_measure, QVN_TD_NOTICE_BDA_UNCALIBRATED},
        std::pair{BdaNotice::malformed_id, QVN_TD_NOTICE_BDA_MALFORMED},
    };
public:
    /// @brief Encodes a tuner failure, reporting an unknown role.
    /// @param error The application failure.
    /// @param on_unknown The unknown-role callback.
    /// @return The wire status.
    template<typename OnUnknown>
    [[nodiscard]] std::int32_t write(Error error, OnUnknown&& on_unknown) const
    {
        return map_status(errors, error, QVN_TD_FAILED, std::forward<OnUnknown>(on_unknown));
    }

    /// @brief Decodes a tuner status, reporting an unknown wire value.
    /// @param status The raw wire status.
    /// @param on_unknown The unknown-status callback.
    /// @return The application failure.
    template<typename OnUnknown>
    [[nodiscard]] Error read(std::int32_t status, OnUnknown&& on_unknown) const
    {
        if (status < QVN_TD_BUSY || status > QVN_TD_INVALID_REQUEST) {
            on_unknown(status);
            return Error::failed;
        }
        std::array<std::pair<WireStatus, Error>, errors.size()> reversed{};
        std::ranges::transform(errors, reversed.begin(), [](const auto& entry) { return std::pair{entry.second, entry.first}; });
        return map_status(reversed, static_cast<WireStatus>(status), Error::failed,
            [&](WireStatus unknown) { on_unknown(static_cast<std::int32_t>(unknown)); });
    }

    /// @brief Encodes a BDA notice, reporting an unknown role.
    /// @param notice The notice.
    /// @param on_unknown The unknown-notice callback.
    /// @return The wire notice, or -1 when unknown.
    template<typename OnUnknown>
    [[nodiscard]] std::int32_t notice(BdaNotice notice, OnUnknown&& on_unknown) const
    {
        return map_status(notices, notice, static_cast<WireNotice>(-1), std::forward<OnUnknown>(on_unknown));
    }
};

} // namespace qvn::adapters
