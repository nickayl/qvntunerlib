#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "domain/multiplex.hpp"

using namespace qvn::domain;

namespace {

class Describe final : public MultiplexVisitor<std::string> {
public:
    std::string visit(const TerrestrialMultiplex& multiplex) override
    {
        return "terrestrial " + std::to_string(multiplex.bandwidth_hertz()) + (multiplex.plp() ? " plp " + std::to_string(multiplex.plp()->value()) : "");
    }

    std::string visit(const CableMultiplex& multiplex) override { return "cable " + std::to_string(multiplex.symbol_rate()); }

    std::string visit(const SatelliteMultiplex& multiplex) override
    {
        return std::string(multiplex.second_generation() ? "satellite2 " : "satellite ") + std::to_string(multiplex.symbol_rate());
    }

    std::string visit(const AtscMultiplex& multiplex) override { return "atsc " + std::to_string(multiplex.frequency().hertz()); }
};

} // namespace

TEST_CASE("A list of mixed multiplexes answers each by its own kind", "[domain][multiplex]")
{
    const auto carrier = Frequency::from_hertz(546'000'000).value();
    std::vector<std::unique_ptr<Multiplex>> found;
    found.push_back(std::make_unique<TerrestrialMultiplex>(carrier, 8'000'000, std::nullopt));
    found.push_back(std::make_unique<CableMultiplex>(carrier, 6'900'000));
    found.push_back(std::make_unique<TerrestrialMultiplex>(carrier, 7'000'000, Plp::from(3).value()));
    found.push_back(std::make_unique<SatelliteMultiplex>(Frequency::from_hertz(11'766'000'000).value(), Polarisation::vertical, 29'900'000, true));
    found.push_back(std::make_unique<AtscMultiplex>(carrier));
    Describe describe;

    std::vector<std::string> said;
    for (const auto& multiplex : found) {
        said.push_back(multiplex->accept(describe));
    }

    CHECK(said
        == std::vector<std::string>{"terrestrial 8000000", "cable 6900000", "terrestrial 7000000 plp 3", "satellite2 29900000",
            "atsc 546000000"});
}

TEST_CASE("A first-generation multiplex names no pipe, and pipe zero is a pipe", "[domain][multiplex]")
{
    const auto carrier = Frequency::from_hertz(498'000'000).value();

    CHECK_FALSE(TerrestrialMultiplex(carrier, 8'000'000, std::nullopt).plp().has_value());
    CHECK(TerrestrialMultiplex(carrier, 8'000'000, Plp::from(0).value()).plp().has_value());
}
TEST_CASE("A second-generation terrestrial carrier need not select a pipe", "[domain][multiplex]")
{
    const auto carrier = Frequency::from_hertz(498'000'000).value();
    const TerrestrialMultiplex first(carrier, 8'000'000, std::nullopt);
    const TerrestrialMultiplex second(carrier, 8'000'000, std::nullopt, TerrestrialGeneration::second);
    const TerrestrialMultiplex selected(carrier, 8'000'000, Plp::from(0).value(), TerrestrialGeneration::first);
    CHECK(first.generation() == TerrestrialGeneration::first);
    CHECK(second.generation() == TerrestrialGeneration::second);
    CHECK_FALSE(second.plp());
    CHECK(selected.generation() == TerrestrialGeneration::second);
    CHECK(selected.plp()->value() == 0);
}
