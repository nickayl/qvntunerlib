#include "application/channel_numbering.hpp"

#include <algorithm>
#include <tuple>

namespace qvn::application {

namespace {

auto identity_of(const ScannedService& service)
{
    return std::tuple(service.original_network, service.transport_stream, service.service.value());
}

} // namespace

std::vector<NumberedService> ChannelNumbering::number(std::span<const ScannedService> services) const
{
    std::vector<ScannedService> ordered(services.begin(), services.end());
    std::ranges::sort(ordered, [](const ScannedService& left, const ScannedService& right) {
        if (identity_of(left) != identity_of(right)) {
            return identity_of(left) < identity_of(right);
        }
        if (left.carrier.has_value() != right.carrier.has_value()) {
            return left.carrier.has_value();
        }
        if (left.carrier != right.carrier) {
            return left.carrier < right.carrier;
        }
        if (left.lcn.has_value() != right.lcn.has_value()) {
            return left.lcn.has_value();
        }
        return std::tie(left.lcn, left.name) < std::tie(right.lcn, right.name);
    });
    const auto duplicates = std::ranges::unique(ordered, {}, identity_of);
    ordered.erase(duplicates.begin(), duplicates.end());

    std::vector<NumberedService> numbered;
    numbered.reserve(ordered.size());
    std::vector<ScannedService> displaced;
    std::vector<ScannedService> unnumbered;
    std::uint32_t highest = 0;
    for (const ScannedService& service : ordered) {
        if (!service.lcn) {
            unnumbered.push_back(service);
            continue;
        }

        const std::uint32_t claimed = service.lcn->value();
        highest = std::max(highest, claimed);
        const bool taken = std::ranges::any_of(numbered, [claimed](const NumberedService& given) { return given.number == claimed; });
        if (taken) {
            displaced.push_back(service);
        } else {
            numbered.push_back(NumberedService{service, claimed});
        }
    }

    for (const auto* rest : {&displaced, &unnumbered}) {
        for (const ScannedService& service : *rest) {
            numbered.push_back(NumberedService{service, ++highest});
        }
    }

    std::ranges::sort(numbered, {}, &NumberedService::number);
    return numbered;
}

} // namespace qvn::application
