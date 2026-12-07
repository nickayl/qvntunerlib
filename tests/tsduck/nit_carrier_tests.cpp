#include "adapters/tsduck/nit_carrier_reader.hpp"
#include "adapters/tsduck/tsduck_failure.hpp"
#include "adapters/native_carrier_wire.hpp"
#include "adapters/tsduck/tsduck_tuner.hpp"
#include "adapters/tsduck/tsduck_multiplex_stream.hpp"
#include "adapters/tsduck/tsduck_platform.hpp"
#include "adapters/tsduck/tsduck_backend.hpp"
#include "host/backend_catalogue.hpp"
#if defined(_WIN32)
#include "adapters/bda/bda_vendor_extensions.hpp"
#endif
#include "application/multiplex_key.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "tsDuckContext.h"
#include "tsNIT.h"
#include "tsPAT.h"
#include "tsSDT.h"
#include "tsServiceDescriptor.h"
#include "tsOneShotPacketizer.h"
#include "tsT2DeliverySystemDescriptor.h"
#include "tsTerrestrialDeliverySystemDescriptor.h"
#include "tsTSPacket.h"

#include <catch2/catch_test_macros.hpp>

using namespace qvn;
using namespace std::chrono_literals;

TEST_CASE("A native backend retains its platform when its catalogue is destroyed", "[tsduck][composition]")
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
    REQUIRE_FALSE(observer.expired());
    CHECK(backend->tuner(0));
    CHECK(backend->inventory());
    backend.reset();
    CHECK(observer.expired());
    CHECK_THROWS_AS(adapters::TsduckBackend((application::BackendRequest{"unused", 500ms}), nullptr), std::invalid_argument);
}

namespace {

struct TestPlatform {
#if defined(_WIN32)
    adapters::BdaVendorExtensions registry;
    std::shared_ptr<const adapters::TsduckPlatform> value = adapters::TsduckPlatform::create(registry);
#else
    std::shared_ptr<const adapters::TsduckPlatform> value = adapters::TsduckPlatform::create();
#endif
};


const domain::TerrestrialMultiplex requested(domain::Frequency::from_hertz(546000000).value(),
    8000000, std::nullopt, domain::TerrestrialGeneration::second);

void append(std::ofstream& file, ts::DuckContext& duck, const ts::AbstractTable& table, ts::PID pid)
{
    ts::OneShotPacketizer packetizer(duck, pid);
    packetizer.addTable(duck, table);
    ts::TSPacketVector packets;
    packetizer.getPackets(packets);
    for (const auto& packet : packets) { file.write(reinterpret_cast<const char*>(packet.b), ts::PKT_SIZE); }
}

void announce(ts::DuckContext& duck, ts::NIT& nit, uint16_t stream, uint8_t pipe, uint64_t frequency,
    uint16_t system = 22, uint8_t width = 0)
{
    ts::T2DeliverySystemDescriptor descriptor;
    descriptor.plp_id = pipe;
    descriptor.T2_system_id = system;
    descriptor.has_extension = true;
    descriptor.bandwidth = width;
    descriptor.cells.emplace_back();
    descriptor.cells.back().centre_frequency.push_back(frequency);
    nit.transports[ts::TransportStreamId(stream, 1)].descs.add(duck, descriptor);
}

class EmulatedTuner final {
public:
    explicit EmulatedTuner(bool multiple, bool nonstandard_nit = false)
        : base_(std::filesystem::temp_directory_path() /
            ("qvn-t2-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))),
          xml_(base_), recording_(base_)
    {
        xml_ += ".xml";
        recording_ += ".ts";
        ts::DuckContext duck;
        ts::PAT pat(1, true, 10, nonstandard_nit ? 0x20 : 0x10);
        pat.pmts[1] = 0x100;
        ts::SDT sdt(true, 1, true, 10, 1);
        sdt.services[1].descs.add(duck, ts::ServiceDescriptor(1, u"QVN", u"Test service"));
        ts::NIT nit(true, 1, true, 1);
        announce(duck, nit, 10, 0, 546000000);
        if (multiple) { announce(duck, nit, 11, 1, 546000000); }
        {
            std::ofstream file(recording_, std::ios::binary);
            append(file, duck, pat, 0);
            append(file, duck, sdt, 0x11);
            if (nonstandard_nit) {
                ts::NIT wrong(true, 1, true, 1);
                announce(duck, wrong, 10, 1, 546000000);
                append(file, duck, wrong, 0x10);
                append(file, duck, nit, 0x20);
            } else {
                append(file, duck, nit, 0x10);
            }
            for (int at = 0; at < 100; ++at) { file.write(reinterpret_cast<const char*>(ts::NullPacket.b), ts::PKT_SIZE); }
            REQUIRE(file.good());
        }
        {
            std::ofstream file(xml_);
            const auto absolute = recording_.generic_u8string();
            std::string name;
            for (const auto each : absolute) {
                if (each == u8'&') { name += "&amp;"; }
                else if (each == u8'"') { name += "&quot;"; }
                else if (each == u8'<') { name += "&lt;"; }
                else { name.push_back(static_cast<char>(each)); }
            }
            file << "<tsduck><tuner type=\"DVB-T\"/><channel frequency=\"546000000\" delivery=\"DVB-T2\""
                << " bandwidth=\"8000000\" file=\"" << name << "\"/></tsduck>";
            REQUIRE(file.good());
        }
    }

    ~EmulatedTuner()
    {
        std::error_code ignored;
        std::filesystem::remove(xml_, ignored);
        std::filesystem::remove(recording_, ignored);
    }

    std::string name() const
    {
        const auto text = xml_.u8string();
        return {text.begin(), text.end()};
    }

private:
    std::filesystem::path base_;
    std::filesystem::path xml_;
    std::filesystem::path recording_;
};

} // namespace

TEST_CASE("T2 announcements retain all distinct pipes only for a genuinely multi-pipe frequency", "[tsduck][nit]")
{
    ts::DuckContext duck;
    ts::NIT table(true, 1, true, 1);
    announce(duck, table, 10, 0, 546000000);
    announce(duck, table, 11, 1, 546000000);
    announce(duck, table, 12, 1, 546000000);
    announce(duck, table, 13, 7, 698000000, 99);
    announce(duck, table, 14, 9, 0);
    announce(duck, table, 15, 9, 610000000, 22, 15);
    const auto discovered = adapters::NitCarrierReader().read(duck, table, requested, ts::TransportStreamId(10, 1));
    CHECK(discovered.current_t2);
    CHECK(discovered.multiple_pipes);
    REQUIRE(discovered.carriers.size() == 3);
    std::set<int> selected;
    bool outside = false;
    for (const auto& carrier : discovered.carriers) {
        const auto& terrestrial = dynamic_cast<const domain::TerrestrialMultiplex&>(*carrier);
        if (terrestrial.frequency().hertz() == 546000000) {
            REQUIRE(terrestrial.plp());
            selected.insert(terrestrial.plp()->value());
        } else {
            CHECK(terrestrial.frequency().hertz() == 698000000);
            CHECK_FALSE(terrestrial.plp());
            outside = true;
        }
    }
    CHECK(selected == std::set{0, 1});
    CHECK(outside);
}

TEST_CASE("A single T2 pipe locks without selection on the tuner emulator; multiple pipes are explicitly refused", "[tsduck][nit]")
{
    for (const bool multiple : {false, true}) {
        const EmulatedTuner emulation(multiple);
        TestPlatform platform;
        adapters::TsduckTuner tuner(emulation.name(), 500ms, platform.value);
        const auto lock = tuner.tune(requested);
        INFO(tuner.last_failure());
        REQUIRE(lock);
        const auto services = tuner.read_services();
        INFO((services ? std::string_view("ok") : application::code_of(services.error())));
        INFO(tuner.last_failure());
        if (multiple) {
            REQUIRE_FALSE(services);
            CHECK(services.error() == application::TunerError::plp_required);
            CHECK(tuner.discovered_carriers().size() == 2);
        } else {
            REQUIRE(services);
            CHECK_FALSE(services->empty());
            CHECK(tuner.discovered_carriers().size() == 1);
        }
        REQUIRE(tuner.actual_carrier());
        CHECK(application::MultiplexKeyReader().read(*tuner.actual_carrier()).delivery == application::MultiplexDelivery::dvb_t2);
    }
}

TEST_CASE("The carrier ABI round trip preserves all tuning fields including automatic T2 and pipe zero", "[tsduck][nit]")
{
    const auto f = domain::Frequency::from_hertz(546000000).value();
    const auto s = domain::Frequency::from_hertz(11700000000).value();
    const std::vector<std::shared_ptr<const domain::Multiplex>> carriers{
        std::make_shared<domain::TerrestrialMultiplex>(f, 7000000, std::nullopt),
        std::make_shared<domain::TerrestrialMultiplex>(f, 8000000, std::nullopt, domain::TerrestrialGeneration::second),
        std::make_shared<domain::TerrestrialMultiplex>(f, 8000000, domain::Plp::from(0).value()),
        std::make_shared<domain::CableMultiplex>(f, 6900000),
        std::make_shared<domain::SatelliteMultiplex>(s, domain::Polarisation::right, 27500000, true),
        std::make_shared<domain::AtscMultiplex>(f)};
    adapters::CarrierWireWriter writer;
    application::MultiplexKeyReader keys;
    for (const auto& carrier : carriers) {
        const auto rebuilt = adapters::carrier_from_wire(carrier->accept(writer));
        CHECK(keys.read(*rebuilt) == keys.read(*carrier));
    }
}

TEST_CASE("An announced selected pipe is accepted, an ignored or unconfirmed selection is refused", "[tsduck][nit]")
{
    adapters::NitCarriers announced;
    const auto pipe0 = domain::Plp::from(0).value();
    const auto pipe1 = domain::Plp::from(1).value();
    announced.current_pipe = pipe0;
    CHECK(adapters::verify_pipe(pipe0, announced, true));
    CHECK(adapters::verify_pipe(pipe1, announced, true).error() == application::TunerError::plp_unsupported);
    announced.current_pipe.reset();
    CHECK(adapters::verify_pipe(pipe0, announced, true).error() == application::TunerError::plp_unsupported);
    CHECK(adapters::verify_pipe(pipe0, announced, false));
    announced.multiple_pipes = true;
    CHECK(adapters::verify_pipe(std::nullopt, announced, true).error() == application::TunerError::plp_required);
}

TEST_CASE("The tuner emulator that ignores a selected pipe cannot return the wrong transport as success", "[tsduck][nit]")
{
    const EmulatedTuner emulation(false);
    TestPlatform platform;
    adapters::TsduckTuner tuner(emulation.name(), 500ms, platform.value);
    const auto frequency = requested.frequency();
    const domain::TerrestrialMultiplex honoured(frequency, 8000000, domain::Plp::from(0).value());
    const domain::TerrestrialMultiplex ignored(frequency, 8000000, domain::Plp::from(1).value());
    REQUIRE(tuner.tune(honoured));
    REQUIRE(tuner.read_services());
    REQUIRE(tuner.tune(ignored));
    const auto read = tuner.read_services();
    REQUIRE_FALSE(read);
    CHECK(read.error() == application::TunerError::plp_unsupported);
}

TEST_CASE("A locator rejecting the requested pipe is distinct from a busy or missing tuner", "[tsduck][nit]")
{
    CHECK(adapters::tuner_error_from_report("IDVBTLocator2::put_PhysicalLayerPipeId failed") == application::TunerError::plp_unsupported);
    CHECK(adapters::tuner_error_from_report("cannot start DirectShow graph") == application::TunerError::busy);
    CHECK(adapters::tuner_error_from_report("no such device") == application::TunerError::gone);
    CHECK(adapters::tuner_error_from_report("unclassified") == application::TunerError::failed);
}

TEST_CASE("The strict emulator starts once per scan and repeated service reads use its retained tables", "[tsduck][nit][lifecycle]")
{
    const EmulatedTuner emulation(false);
    TestPlatform platform;
    adapters::TsduckTuner tuner(emulation.name(), 500ms, platform.value);
    REQUIRE(tuner.tune(requested));
    const auto first = tuner.read_services();
    const auto second = tuner.read_services();
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(first->size() == second->size());
    REQUIRE_FALSE(first->empty());
    CHECK(first->front().name == second->front().name);
    CHECK(first->front().service == second->front().service);
}

TEST_CASE("Live selected-pipe verification reads the running emulator without restarting it", "[tsduck][nit][lifecycle]")
{
    const EmulatedTuner emulation(false);
    adapters::StreamOutput output{
        [](std::span<const std::uint8_t>) {},
        [](application::GuideEvent) {},
        [](const application::SignalReading&) {},
        [] {}
    };
    TestPlatform platform;
    adapters::TsduckMultiplexStream stream(emulation.name(), 500ms, std::move(output), platform.value);
    const domain::TerrestrialMultiplex honoured(requested.frequency(), 8000000, domain::Plp::from(0).value());
    const domain::TerrestrialMultiplex ignored(requested.frequency(), 8000000, domain::Plp::from(1).value());
    REQUIRE(stream.start(honoured));
    stream.stop();
    const auto wrong = stream.start(ignored);
    REQUIRE_FALSE(wrong);
    CHECK(wrong.error() == application::TunerError::plp_unsupported);
}

TEST_CASE("Live verification uses the NIT PID named by the PAT, not a misleading default PID", "[tsduck][nit][lifecycle]")
{
    const EmulatedTuner emulation(false, true);
    adapters::StreamOutput output{[](std::span<const std::uint8_t>) {}, [](application::GuideEvent) {},
        [](const application::SignalReading&) {}, [] {}};
    TestPlatform platform;
    adapters::TsduckMultiplexStream stream(emulation.name(), 500ms, std::move(output), platform.value);
    const domain::TerrestrialMultiplex honoured(requested.frequency(), 8000000, domain::Plp::from(0).value());
    REQUIRE(stream.start(honoured));
    stream.stop();
}
