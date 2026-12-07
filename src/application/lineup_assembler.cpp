#include "application/lineup_assembler.hpp"

#include <algorithm>

namespace qvn::application {

std::vector<Channel> LineupAssembler::assemble(const ScanReport& report,
    std::span<const std::shared_ptr<const domain::Multiplex>> carriers) const
{
    std::vector<Channel> channels;
    for (const ReceivedService& received : report.services) {
        const auto carrier = std::ranges::find_if(carriers, [&received](const std::shared_ptr<const domain::Multiplex>& each) {
            return each && MultiplexKeyReader().read(*each) == received.multiplex;
        });
        if (carrier != carriers.end()) {
            channels.push_back(Channel{received.numbered, *carrier});
        }
    }
    return channels;
}

} // namespace qvn::application