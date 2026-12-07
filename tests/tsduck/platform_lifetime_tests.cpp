#include "adapters/tsduck/tsduck_backend.hpp"
#include "adapters/tsduck/tsduck_platform.hpp"
#include "host/backend_catalogue.hpp"
#if defined(_WIN32)
#include "adapters/bda/bda_vendor_extensions.hpp"
#endif

#include <chrono>
#include <memory>
#include <utility>
#include <catch2/catch_test_macros.hpp>

using namespace qvn;
using namespace std::chrono_literals;

TEST_CASE("A tuner and inventory retain the platform after their backend and catalogue are destroyed", "[tsduck][composition]")
{
#if defined(_WIN32)
    adapters::BdaVendorExtensions registry;
    std::shared_ptr<const adapters::TsduckPlatform> platform = adapters::TsduckPlatform::create(registry);
#else
    std::shared_ptr<const adapters::TsduckPlatform> platform = adapters::TsduckPlatform::create();
#endif
    std::weak_ptr<const adapters::TsduckPlatform> observer = platform;
    std::unique_ptr<application::TunerBackend> backend;
    {
        host::BackendCatalogue catalogue;
        REQUIRE(catalogue.add("tsduck", [platform](application::BackendRequest request) {
            return std::make_unique<adapters::TsduckBackend>(std::move(request), platform);
        }));
        auto made = catalogue.make("tsduck", {"unused", 500ms});
        REQUIRE(made);
        backend = std::move(*made);
        platform.reset();
    }
    auto tuner = backend->tuner(0);
    auto inventory = backend->inventory();
    REQUIRE(tuner);
    REQUIRE(inventory);
    backend.reset();
    REQUIRE_FALSE(observer.expired());
    CHECK_FALSE(tuner->read_services());
    tuner.reset();
    REQUIRE_FALSE(observer.expired());
    inventory.reset();
    CHECK(observer.expired());
}
