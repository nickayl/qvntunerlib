#include "application/lineup_guide.hpp"

#include <vector>

namespace qvn::application {

LineupGuide::LineupGuide(const LineupSource& lineup, const GuideEventSource& events) : lineup_(lineup), events_(events) {}

std::string LineupGuide::document() const
{
    std::vector<GuideChannel> channels;
    for (const NumberedService& listed : lineup_.services()) {
        channels.push_back(GuideChannel{listed.service.original_network, listed.service.transport_stream, listed.service.service,
            listed.number, listed.service.name});
    }
    const std::vector<GuideEvent> events = events_.events();
    auto document = GuideAssembler().assemble(events, channels);
    return document ? std::move(*document) : GuideAssembler().assemble({}).value();
}

} // namespace qvn::application
