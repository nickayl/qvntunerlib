#include "delivery/native_api_frontend.hpp"

#include <string>
#include <utility>

namespace qvn::delivery {

NativeApiFrontend::NativeApiFrontend(const application::GuideSource& guide, std::shared_ptr<spdlog::logger> logger)
    : DeliveryFrontend(std::move(logger)), guide_(guide)
{
}

NativeApiFrontend::~NativeApiFrontend()
{
    // The routes read members of this leaf: serving ends before they go.
    stop();
}

void NativeApiFrontend::mount(httplib::Server& server)
{
    server.Get("/api/v1/guide.xml", [this](const httplib::Request&, httplib::Response& response) {
        const std::string document = guide_.document();
        log().debug("The guide was served: {} bytes.", document.size());
        response.set_content(document, "application/xml; charset=utf-8");
    });
    server.Get("/api/v1/health", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(R"({"status":"ok","api":1})", "application/json");
    });
}

} // namespace qvn::delivery