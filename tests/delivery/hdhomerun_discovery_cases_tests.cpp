#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "delivery/hdhomerun_discovery.hpp"

using qvn::delivery::HdHomeRunDiscovery;

namespace {

nlohmann::json cases()
{
    std::ifstream file(QVN_CONTRACT_DIR "/hdhomerunDiscoveryCases.json");
    return nlohmann::json::parse(file);
}

std::vector<std::uint8_t> bytes_of(const std::string& hex)
{
    std::vector<std::uint8_t> bytes;
    for (std::size_t at = 0; at + 2 <= hex.size(); at += 2) {
        bytes.push_back(static_cast<std::uint8_t>(std::stoul(hex.substr(at, 2), nullptr, 16)));
    }
    return bytes;
}

std::uint32_t id_of(const nlohmann::json& entry, const char* name)
{
    return static_cast<std::uint32_t>(std::stoul(entry.at(name).get<std::string>(), nullptr, 16));
}

} // namespace

TEST_CASE("Every request of the shared cases is answered by the device it asks", "[delivery][discovery][contract]")
{
    const auto shared = cases();
    REQUIRE_FALSE(shared.at("requests").empty());
    for (const auto& entry : shared.at("requests")) {
        INFO(entry.at("name").get<std::string>());
        CHECK(HdHomeRunDiscovery(id_of(entry, "answeredBy"), 1).answers(bytes_of(entry.at("datagram").get<std::string>())));
    }
}

TEST_CASE("Every reply of the shared cases is written byte for byte", "[delivery][discovery][contract]")
{
    const auto shared = cases();
    REQUIRE_FALSE(shared.at("replies").empty());
    for (const auto& entry : shared.at("replies")) {
        INFO(entry.at("name").get<std::string>());
        const HdHomeRunDiscovery device(id_of(entry, "deviceId"), entry.at("tunerCount").get<std::uint8_t>());
        const auto written = device.reply(entry.at("baseUrl").get<std::string>());
        REQUIRE(written.has_value());
        CHECK(*written == bytes_of(entry.at("datagram").get<std::string>()));
    }
}