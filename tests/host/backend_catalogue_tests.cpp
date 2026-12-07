#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "host/backend_catalogue.hpp"
#include "refusal.hpp"

using qvn::application::BackendRequest;
using qvn::host::BackendCatalogue;

namespace {

// Remembers what it was told; makes nothing.
class ToldBackend final : public qvn::application::TunerBackend {
public:
    explicit ToldBackend(BackendRequest request) : told(std::move(request)) {}

    std::size_t tuners() const override { return 2; }
    std::unique_ptr<qvn::application::Tuner> tuner(std::size_t) const override { return nullptr; }
    std::unique_ptr<qvn::application::ReceptionFactory> reception(qvn::application::GuideStore&, qvn::application::SignalBoard&) const override
    {
        return nullptr;
    }
    std::unique_ptr<qvn::application::DeviceInventory> inventory() const override { return nullptr; }

    BackendRequest told;
};

BackendCatalogue::Maker told()
{
    return [](BackendRequest request) { return std::make_unique<ToldBackend>(std::move(request)); };
}

} // namespace

TEST_CASE("A backend is made by its name and told what was asked", "[host][backends]")
{
    BackendCatalogue catalogue;
    REQUIRE(catalogue.add("second", told()));
    REQUIRE(catalogue.add("first", told()));

    const auto made = catalogue.make("second", BackendRequest{"10.0.0.7", std::chrono::seconds(3)});

    REQUIRE(made.has_value());
    const auto& backend = dynamic_cast<const ToldBackend&>(**made);
    CHECK(backend.told.source == "10.0.0.7");
    CHECK(backend.told.lock_wait == std::chrono::seconds(3));
    CHECK(catalogue.names() == std::vector<std::string>{"first", "second"});
}

TEST_CASE("An unknown name is refused with the names the build holds, and matching is exact", "[host][backends]")
{
    BackendCatalogue catalogue;
    catalogue.add("tsduck", told());
    catalogue.add("recording", told());

    CHECK(refusal_of(catalogue.make("satip", {})) == "unknown backend: satip (this build holds: recording, tsduck)");
    CHECK_FALSE(catalogue.make("TSDUCK", {}).has_value());
    CHECK_FALSE(catalogue.make("tsduck ", {}).has_value());
    CHECK_FALSE(catalogue.make("", {}).has_value());
    CHECK(refusal_of(BackendCatalogue().make("tsduck", {})) == "unknown backend: tsduck (this build holds: )");
}

TEST_CASE("A name already held keeps its first backend", "[host][backends]")
{
    BackendCatalogue catalogue;
    REQUIRE(catalogue.add("one", told()));

    CHECK_FALSE(catalogue.add("one", [](BackendRequest) { return std::unique_ptr<qvn::application::TunerBackend>(); }));
    CHECK(catalogue.make("one", {}).value() != nullptr);
    CHECK(catalogue.names().size() == 1);
}