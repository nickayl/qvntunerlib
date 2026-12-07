#include "domain/frequency.hpp"

namespace qvn::domain {

std::expected<Frequency, ValueError> Frequency::from_hertz(std::uint64_t hertz) noexcept
{
    if (hertz < lowest_hertz) {
        return std::unexpected(ValueError::below_range);
    }
    if (hertz > highest_hertz) {
        return std::unexpected(ValueError::above_range);
    }
    return Frequency(hertz);
}

} // namespace qvn::domain