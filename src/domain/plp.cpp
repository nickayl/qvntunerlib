#include "domain/plp.hpp"

namespace qvn::domain {

std::expected<Plp, ValueError> Plp::from(int identifier) noexcept
{
    if (identifier < 0) {
        return std::unexpected(ValueError::below_range);
    }
    if (identifier > highest) {
        return std::unexpected(ValueError::above_range);
    }
    return Plp(static_cast<std::uint8_t>(identifier));
}

} // namespace qvn::domain