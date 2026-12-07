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
    std::ranges::sort(ordered, {}, identity_of);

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