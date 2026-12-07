#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "host/host_options.hpp"
#include "application/multiplex_key.hpp"
#include "refusal.hpp"

using Catch::Matchers::ContainsSubstring;
using qvn::host::HostOptionsReader;

namespace {

auto read(std::vector<std::string_view> arguments)
{
    return HostOptionsReader().read(arguments);
}

} // namespace

TEST_CASE("Carriers alone give a device on loopback with discovery off", "[host][options]")
{
    const auto options = read({"--carrier", "546000000", "--carrier", "682000000", "--carrier", "546000000"});

    REQUIRE(options.has_value());
    CHECK(options->device == ":0");
    CHECK(options->listen == "127.0.0.1");
    CHECK(options->port == 5004);
    CHECK_FALSE(options->discovery);
    CHECK_FALSE(options->verbose);
    REQUIRE(options->carrier_plan->carriers().size() == 2);
    CHECK(options->carrier_plan->carriers()[0]->frequency().hertz() == 546'000'000);
    CHECK(options->carrier_plan->carriers()[1]->frequency().hertz() == 682'000'000);
}

TEST_CASE("Every option is read", "[host][options]")
{
    const auto options = read({"--device", ":1", "--listen", "0.0.0.0", "--port", "65535", "--device-id", "1070a1b2", "--name", "Sala",
        "--discovery", "--verbose", "--carrier", "546000000"});

    REQUIRE(options.has_value());
    CHECK(options->device == ":1");
    CHECK(options->listen == "0.0.0.0");
    CHECK(options->port == 65535);
    CHECK(options->device_id == 0x1070A1B2);
    CHECK(options->name == "Sala");
    CHECK(options->discovery);
    CHECK(options->verbose);
}

TEST_CASE("A command line without a carrier uses the European band plan", "[host][options]")
{
    const auto options = read({});
    REQUIRE(options.has_value());
    CHECK(options->carrier_plan->groups().size() == 36);
    CHECK(options->carrier_plan->carriers().size() == 72);
    CHECK(read({"--discovery"})->carrier_plan->groups().size() == 36);
}

TEST_CASE("A value that is not what its option takes is refused by name", "[host][options]")
{
    const std::vector<std::vector<std::string_view>> refused{
        {"--carrier", "0"},           {"--carrier", "546000000Hz"}, {"--carrier", "-1"},         {"--carrier", "99999999999999999999"},
        {"--carrier", ""},            {"--port", "0"},              {"--port", "65536"},         {"--port", "80a"},
        {"--listen", "localhost"},    {"--listen", "1.2.3"},        {"--listen", "1.2.3.256"},   {"--listen", "1.2.3.4.5"},
        {"--listen", "1..3.4"},       {"--listen", "1.2.3.4."},     {"--device-id", "FFFFFFFF"}, {"--device-id", "00000000"},
        {"--device-id", "10AB12C"},   {"--device-id", "10AB12CDE"}, {"--device-id", "10AB12CG"}, {"--name", ""},
        {"--name", "a\"b"},           {"--name", "a\\b"},           {"--name", "caff\xC3\xA8"},  {"--name", std::string_view("a\nb")},
        {"--device", ""},
    };

    for (std::vector<std::string_view> arguments : refused) {
        arguments.insert(arguments.end(), {"--carrier", "546000000"});
        const auto options = read(arguments);
        INFO(arguments[0] << ' ' << arguments[1]);
        REQUIRE_FALSE(options.has_value());
        CHECK_THAT(options.error(), ContainsSubstring(std::string(arguments[0])));
    }
}

TEST_CASE("A name longer than the device may carry is refused, and one at the limit is kept", "[host][options]")
{
    const std::string at_limit(64, 'n');
    const std::string past_limit(65, 'n');

    CHECK(read({"--carrier", "546000000", "--name", at_limit}).has_value());
    CHECK_FALSE(read({"--carrier", "546000000", "--name", past_limit}).has_value());
}

TEST_CASE("An unknown option and an option left without its value are refused", "[host][options]")
{
    CHECK(refusal_of(read({"--carrier", "546000000", "--record"})) == "unknown option: --record");
    CHECK(refusal_of(read({"546000000"})) == "unknown option: 546000000");
    CHECK(refusal_of(read({"--carrier", "546000000", "--port"})) == "missing value of --port");
    CHECK(refusal_of(read({"--carrier"})) == "missing value of --carrier");
}
TEST_CASE("The guide port and the listening time are read, and their bounds refused by name", "[host][options]")
{
    const auto options = read({"--carrier", "546000000", "--api-port", "6000", "--guide-seconds", "0"});
    REQUIRE(options.has_value());
    CHECK(options->api_port == 6000);
    CHECK(options->guide_listen == std::chrono::seconds(0));
    CHECK(read({"--carrier", "546000000"})->api_port == 5005);
    CHECK(read({"--carrier", "546000000"})->guide_listen == std::chrono::seconds(20));
    CHECK(read({"--carrier", "546000000", "--guide-seconds", "600"}).has_value());

    CHECK_THAT(read({"--carrier", "546000000", "--guide-seconds", "601"}).error(), ContainsSubstring("--guide-seconds"));
    CHECK_THAT(read({"--carrier", "546000000", "--guide-seconds", "-1"}).error(), ContainsSubstring("--guide-seconds"));
    CHECK_THAT(read({"--carrier", "546000000", "--api-port", "0"}).error(), ContainsSubstring("--api-port"));
    CHECK(refusal_of(read({"--carrier", "546000000", "--api-port", "5004"})) == "--port and --api-port name one port");
    CHECK(refusal_of(read({"--carrier", "546000000", "--port", "7000", "--api-port", "7000"})) == "--port and --api-port name one port");
}
TEST_CASE("A recording takes the place of the carriers, and the two together are refused", "[host][options]")
{
    const auto options = read({"--emulate", "mux.ts"});
    REQUIRE(options.has_value());
    CHECK(options->emulate == "mux.ts");
    CHECK(options->carrier_plan->carriers().size() == 1);

    CHECK(refusal_of(read({"--emulate", "mux.ts", "--carrier", "546000000"})) == "--emulate takes the place of --carrier");
    CHECK_THAT(read({"--emulate", ""}).error(), ContainsSubstring("--emulate"));
    CHECK(refusal_of(read({"--emulate"})) == "missing value of --emulate");
}
TEST_CASE("A backend is asked by a lower-case word, and a recording chooses its own", "[host][options]")
{
    CHECK(read({"--carrier", "546000000"})->backend == "tsduck");
    CHECK(read({"--carrier", "546000000", "--backend", "satip", "--device", "10.0.0.7"})->backend == "satip");

    const auto recording = read({"--emulate", "mux.ts"});
    REQUIRE(recording.has_value());
    CHECK(recording->backend == "recording");
    CHECK(recording->device == "mux.ts");

    CHECK(refusal_of(read({"--emulate", "mux.ts", "--backend", "tsduck"})) == "--emulate chooses the backend itself");
    for (const char* name : {"", "SatIp", "sat-ip", "sat ip", "../x", "satip2"}) {
        INFO(name);
        CHECK_THAT(read({"--carrier", "546000000", "--backend", name}).error(), ContainsSubstring("--backend"));
    }
}
TEST_CASE("Configuration and command line share validation and command line precedence", "[host][options]")
{
    const std::vector<std::string_view> command{"--carrier", "682000000", "--name", "Office", "--no-discovery"};
    const auto options = HostOptionsReader().read(command,
        "# receiver\r\ncarrier=546000000\r\ncarrier=474000000\n name = Living room\nport=6100\n"
        "discovery=true\nverbose=true\nbackend=satip\ndevice=10.0.0.7\n");
    REQUIRE(options.has_value());
    REQUIRE(options->carrier_plan->carriers().size() == 1);
    CHECK(options->carrier_plan->carriers().front()->frequency().hertz() == 682'000'000);
    CHECK(options->port == 6100);
    CHECK(options->name == "Office");
    CHECK(options->backend == "satip");
    CHECK(options->device == "10.0.0.7");
    CHECK_FALSE(options->discovery);
    CHECK(options->verbose);
}

TEST_CASE("The chosen command line source replaces the configured source", "[host][options]")
{
    const std::vector<std::string_view> recording{"--emulate", "mux.ts"};
    const auto options = HostOptionsReader().read(recording, "carrier=546000000\nbackend=satip\n");
    REQUIRE(options.has_value());
    CHECK(options->backend == "recording");
    CHECK(options->device == "mux.ts");
    const std::vector<std::string_view> carrier{"--carrier", "546000000"};
    const auto real = HostOptionsReader().read(carrier, "emulate=mux.ts\n");
    REQUIRE(real.has_value());
    CHECK(real->emulate.empty());
    CHECK(real->backend == "tsduck");
    CHECK(real->carrier_plan->carriers().front()->frequency().hertz() == 546'000'000);
}

TEST_CASE("Malformed configuration is refused by line even if overridden", "[host][options]")
{
    const std::vector<std::string_view> command{"--carrier", "546000000", "--port", "6100"};
    for (const std::string_view invalid : {"port=65536", "unknown=1", "discovery=yes", "name", "carrier=0", "name=", "port=--verbose"}) {
        INFO(invalid);
        const auto options = HostOptionsReader().read(command, std::string("# comment\n") + std::string(invalid));
        REQUIRE_FALSE(options.has_value());
        CHECK_THAT(options.error(), ContainsSubstring("--config line 2"));
    }
    CHECK_THAT(HostOptionsReader().read(command, "port=6100\nport=6101").error(), ContainsSubstring("duplicate key: port"));
    CHECK_THAT(HostOptionsReader().read(command, std::string(65537, 'x')).error(), ContainsSubstring("65536"));
    CHECK(HostOptionsReader().read(command, std::string("#") + std::string(65535, 'x')).has_value());
}

TEST_CASE("Configuration literals beginning with dashes are not options", "[host][options]")
{
    CHECK(read({"--carrier", "546000000", "--name", "--x", "--device", "--device123"})->name == "--x");
    const auto literal = HostOptionsReader().read({}, "carrier=546000000\nname=--verbose\ndevice=--x\n");
    REQUIRE(literal.has_value());
    CHECK(literal->name == "--verbose");
    CHECK(literal->device == "--x");
    CHECK_FALSE(literal->verbose);
    const char nul_line[] = "carrier=546000000\nname=X\0Y";
    CHECK_THAT(HostOptionsReader().read({}, std::string_view(nul_line, sizeof(nul_line) - 1)).error(), ContainsSubstring("--config line 2"));
    const std::vector<std::string_view> doubled{"--config", "a", "--config", "b"};
    CHECK_THAT(HostOptionsReader().read_with_file(doubled).error(), ContainsSubstring("duplicate --config"));
    const std::string folder = std::filesystem::temp_directory_path().string();
    const std::vector<std::string_view> directory{"--config", folder};
    CHECK_THAT(HostOptionsReader().read_with_file(directory).error(), ContainsSubstring("regular file"));
}

TEST_CASE("A child cannot expose its ports or turn on discovery", "[host][options]")
{
    const auto options = read({"--child", "1234", "--listen", "0.0.0.0", "--port", "5004", "--api-port", "5004", "--discovery", "--data", "data folder"});
    REQUIRE(options.has_value());
    CHECK(options->parent == 1234);
    CHECK(options->data == "data folder");
    CHECK(options->listen == "127.0.0.1");
    CHECK(options->port == 0);
    CHECK(options->api_port == 0);
    CHECK_FALSE(options->discovery);
    CHECK(options->carrier_plan->groups().size() == 36);
    for (const std::string_view malformed : {"0", "-1", "4294967296", "1a", ""}) {
        CHECK_THAT(read({"--child", malformed}).error(), ContainsSubstring("--child"));
    }
    CHECK(read({"--child", "1234", "--port", "0", "--api-port", "0"}).has_value());
}

TEST_CASE("The lock and scan-release wait has an explicit finite bound", "[host][options]")
{
    CHECK(read({"--carrier", "546000000"})->lock_wait == std::chrono::milliseconds(8000));
    CHECK(read({"--carrier", "546000000", "--lock-wait-ms", "1"})->lock_wait == std::chrono::milliseconds(1));
    CHECK(read({"--carrier", "546000000", "--lock-wait-ms", "60000"})->lock_wait == std::chrono::milliseconds(60000));
    for (const std::string_view malformed : {"0", "60001", "-1", "100x", "4294967296"}) {
        CHECK_THAT(read({"--carrier", "546000000", "--lock-wait-ms", malformed}).error(), ContainsSubstring("--lock-wait-ms"));
    }
}

TEST_CASE("The IPv4-only bind contract names IPv6 refusals", "[host][options]")
{
    CHECK(read({"--carrier", "546000000", "--listen", "127.0.0.2"}).has_value());
    CHECK_THAT(read({"--carrier", "546000000", "--listen", "::1"}).error(), ContainsSubstring("--listen"));
    CHECK_THAT(read({"--carrier", "546000000", "--listen", "[::1]"}).error(), ContainsSubstring("--listen"));
}

TEST_CASE("Host carrier grammar preserves delivery parameters and rejects a malformed spec by name", "[host][options]")
{
    const auto options = read({"--carrier", "546000000", "--carrier", "t:546000000:8000000", "--carrier", "t2:546000000:8000000:0",
        "--carrier", "c:400000000:6900000", "--carrier", "s:11700000000:v:27500000:2", "--carrier", "a:570000000"});
    REQUIRE(options.has_value());
    const auto candidates = options->carrier_plan->carriers();
    REQUIRE(candidates.size() == 5);
    qvn::application::MultiplexKeyReader reader;
    CHECK(reader.read(*candidates[0]).delivery == qvn::application::MultiplexDelivery::dvb_t);
    CHECK(reader.read(*candidates[1]).delivery == qvn::application::MultiplexDelivery::dvb_t2);
    CHECK(reader.read(*candidates[1]).plp == qvn::domain::Plp::from(0).value());
    CHECK(reader.read(*candidates[2]).symbol_rate == 6'900'000);
    CHECK(reader.read(*candidates[3]).polarisation == qvn::domain::Polarisation::vertical);
    CHECK(reader.read(*candidates[3]).delivery == qvn::application::MultiplexDelivery::dvb_s2);
    CHECK(reader.read(*candidates[4]).delivery == qvn::application::MultiplexDelivery::atsc);
    CHECK_THAT(read({"--carrier", "t2:546000000:8000000:256"}).error(), ContainsSubstring("--carrier"));
    CHECK_THAT(read({"--carrier", "future:546000000"}).error(), ContainsSubstring("carrier.unknown_kind"));
    CHECK_THAT(read({"--carrier", "t:0"}).error(), ContainsSubstring("carrier.range"));
    CHECK_THAT(read({"--carrier", "t:546000000:"}).error(), ContainsSubstring("carrier.syntax"));
    CHECK(read({"--carrier", "private:546000000"}).error().find("private") == std::string::npos);
}

TEST_CASE("SAT>IP is opt-in, has a distinct port, and cannot be enabled in child mode", "[host][options]")
{
    const auto defaults = read({});
    REQUIRE(defaults);
    CHECK_FALSE(defaults->satip);
    CHECK(defaults->satip_port == 8554);
    CHECK(defaults->satip_description_port == 8555);
    const auto enabled = HostOptionsReader().read(std::vector<std::string_view>{}, "satip=true\nsatip-port=9554\n");
    REQUIRE(enabled);
    CHECK(enabled->satip);
    CHECK(enabled->satip_port == 9554);
    CHECK_FALSE(read({"--satip", "--satip-port", "5004"}));
    CHECK_FALSE(read({"--satip", "--satip-port", "0"}));
    CHECK_FALSE(read({"--satip", "--satip-description-port", "8554"}));
    const auto child = read({"--satip", "--child", "1"});
    REQUIRE(child);
    CHECK_FALSE(child->satip);
    const auto disabled = read({"--satip", "--no-satip"});
    REQUIRE(disabled);
    CHECK_FALSE(disabled->satip);
}
