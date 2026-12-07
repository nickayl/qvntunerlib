#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "delivery/hdhomerun_documents.hpp"

using namespace qvn::delivery;
using qvn::application::NumberedService;
using qvn::application::ScannedService;
using qvn::domain::ServiceId;

namespace {

const DeviceIdentity device{"10AB12CD", "Quven tuner", "http://127.0.0.1:5004", 1};

NumberedService numbered(std::uint32_t number, std::string name)
{
    return NumberedService{ScannedService{8572, 203, ServiceId(1551), std::nullopt, std::move(name)}, number};
}

} // namespace

TEST_CASE("The discovery document names the device, its tuners and its line-up", "[delivery][hdhomerun]")
{
    CHECK(HdHomeRunDocuments().discover(device)
        == R"({"FriendlyName":"Quven tuner","ModelNumber":"QVNTUNER","FirmwareName":"qvntuner","DeviceID":"10AB12CD",)"
           R"("TunerCount":1,"BaseURL":"http://127.0.0.1:5004","LineupURL":"http://127.0.0.1:5004/lineup.json"})");
}

TEST_CASE("The line-up lists each service under its number with its stream address", "[delivery][hdhomerun]")
{
    const std::vector services{numbered(1, "Rai 1"), numbered(2, "Rai 2")};

    CHECK(HdHomeRunDocuments().lineup(device, services)
        == R"([{"GuideNumber":"1","GuideName":"Rai 1","URL":"http://127.0.0.1:5004/auto/v1"},)"
           R"({"GuideNumber":"2","GuideName":"Rai 2","URL":"http://127.0.0.1:5004/auto/v2"}])");
}

TEST_CASE("A name with quotes, a backslash or a control character stays one JSON string", "[delivery][hdhomerun]")
{
    const std::vector services{numbered(7, std::string("La \"7\" \\ d\n\x01") + "\xC3\xA8")};

    CHECK(HdHomeRunDocuments().lineup(device, services)
        == std::string(R"([{"GuideNumber":"7","GuideName":"La \"7\" \\ d\u000a\u0001)") + "\xC3\xA8"
            + R"(","URL":"http://127.0.0.1:5004/auto/v7"}])");
}

TEST_CASE("A service that announces no name is listed by its identifiers", "[delivery][hdhomerun]")
{
    const std::vector services{numbered(40, "")};

    CHECK(HdHomeRunDocuments().lineup(device, services)
        == R"([{"GuideNumber":"40","GuideName":"8572.203.1551","URL":"http://127.0.0.1:5004/auto/v40"}])");
}

TEST_CASE("No service is an empty list, never a missing document", "[delivery][hdhomerun]")
{
    CHECK(HdHomeRunDocuments().lineup(device, {}) == "[]");
}