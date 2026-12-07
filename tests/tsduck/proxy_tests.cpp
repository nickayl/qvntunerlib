#include "adapters/tsduck/tsduck_backend.hpp"
#include "adapters/tsduck/tsduck_decoding.hpp"
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace qvn;
using namespace std::chrono_literals;

TEST_CASE("Windows proxy receives the file backend and reports the absent file through the ABI", "[tsduck][proxy]")
{
#ifndef QVN_TSDUCK_BRIDGE_AVAILABLE
    SKIP("MSVC TSDuck ABI DLL was not supplied");
#endif
    const adapters::TsFileBackend backend({"qvn-no-such-proxy.ts", 100ms});
    auto tuner = backend.tuner(0);
    const domain::TerrestrialMultiplex carrier(domain::Frequency::from_hertz(474000000).value(), 8000000, std::nullopt);
    const auto locked = tuner->tune(carrier);
    REQUIRE_FALSE(locked.has_value());
    CHECK(locked.error() == application::TunerError::gone);
    const auto devices = backend.inventory()->list();
    REQUIRE(devices);
    REQUIRE(devices->size() == 1);
    CHECK((*devices)[0].name == "Emulated tuner");
    CHECK((*devices)[0].detail == "recording");
    const auto decoder = adapters::TsduckDecoding::open();
    REQUIRE(decoder.has_value());
    const auto another = adapters::TsduckDecoding::open();
    REQUIRE(another.has_value());
    CHECK_FALSE((*another)->services({}).has_value());
    const auto unread = (*decoder)->services({});
    REQUIRE_FALSE(unread.has_value());
    CHECK(unread.error() == application::TunerError::no_signal);
}

TEST_CASE("A DLL-backed replay publishes whole packets and closes every reader on stop", "[tsduck][proxy]")
{
#ifndef QVN_TSDUCK_BRIDGE_AVAILABLE
    SKIP("MSVC TSDuck ABI DLL was not supplied");
#endif
    const auto unique = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto path = std::filesystem::temp_directory_path() / ("qvn-proxy-" + unique + ".ts");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    std::vector<uint8_t> recorded(188 * 40, 0xFF);
    for (std::size_t at = 0; at < recorded.size(); at += 188) {
        recorded[at] = 0x47;
        recorded[at + 1] = 0x1F;
        recorded[at + 2] = 0xFF;
        recorded[at + 3] = 0x10;
    }
    {
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(recorded.data()), static_cast<std::streamsize>(recorded.size()));
        REQUIRE(file.good());
    }
    const auto utf8 = path.u8string();
    const adapters::TsFileBackend backend({std::string(utf8.begin(), utf8.end()), 100ms});
    application::PacketFanOut packets(1 << 20);
    application::GuideStore events(100);
    application::SignalBoard signal(1);
    auto factory = backend.reception(events, signal);
    auto stream = factory->stream(0, packets);
    auto reader = packets.subscribe();
    const domain::TerrestrialMultiplex carrier(domain::Frequency::from_hertz(474000000).value(), 8000000, std::nullopt);
    REQUIRE(stream->start(carrier).has_value());
    const auto read = reader->read(2s);
    REQUIRE(read.has_value());
    REQUIRE(read->size() >= recorded.size());
    CHECK(std::equal(recorded.begin(), recorded.end(), read->begin()));
    stream->stop();
    CHECK_FALSE(signal.read(0).has_value());
    while (reader->read(100ms)) {}
    const auto ended = reader->read(100ms);
    REQUIRE_FALSE(ended.has_value());
    CHECK(ended.error() == application::StreamEnd::source_ended);
}
