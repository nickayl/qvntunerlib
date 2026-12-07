#include "application/lineup_guide.hpp"

#include <vector>

namespace qvn::application {

LineupGuide::LineupGuide(const LineupSource& lineup, const GuideStore& events) : lineup_(lineup), events_(events) {}

std::string LineupGuide::document() const
{
    std::vector<GuideChannel> channels;
    for (const NumberedService& listed : lineup_.services()) {
        channels.push_back(GuideChannel{listed.service.original_network, listed.service.transport_stream, listed.service.service,
            listed.number, listed.service.name});
    }
    const std::vector<GuideEvent> events = events_.events();
    return GuideAssembler().assemble(events, channels);
}

} // namespace qvn::application