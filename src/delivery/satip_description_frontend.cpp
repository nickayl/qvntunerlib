#include "delivery/satip_description_frontend.hpp"

namespace qvn::delivery {

void SatIpDescriptionFrontend::mount(httplib::Server& server)
{
    server.Get("/satip.xml", [this](const httplib::Request&, httplib::Response& response) {
        response.set_content(document_, "application/xml");
    });
}

std::string_view SatIpDescriptionFrontend::log_route(const httplib::Request& request) const
{
    return request.path == "/satip.xml" ? "/satip.xml" : "<unmatched>";
}

} // namespace qvn::delivery
