#include "../support/recording_telemetry.hpp"
/// @file Fuzzes event sections with valid checksums.
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "adapters/tsduck/tsduck_event_reader.hpp"
#include "application/guide_assembler.hpp"
#include "tsDuckContext.h"
#include "tsOneShotPacketizer.h"
#include "tsSection.h"
#include "tsTSPacket.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const std::size_t payload = std::min<std::size_t>(size, 4000);
    const auto section = std::make_shared<ts::Section>(std::uint8_t(0x4E), true, std::uint16_t(1), std::uint8_t(1), true,
        std::uint8_t(0), std::uint8_t(0), data, payload, ts::PID(0x12));
    ts::DuckContext duck;
    ts::OneShotPacketizer packetizer(duck, 0x12);
    packetizer.addSection(section);
    ts::TSPacketVector packets;
    packetizer.getPackets(packets);

    qvn::testing::RecordingTelemetry telemetry;

    qvn::application::GuideStore store(64, telemetry);
    qvn::adapters::TsduckEventReader reader(store, [] { return std::chrono::sys_seconds{}; });
    for (const ts::TSPacket& packet : packets) {
        reader.read({packet.b, ts::PKT_SIZE});
    }
    // Whatever was kept is written out, text and instants included.
    const auto events = store.events();
    static_cast<void>(qvn::application::GuideAssembler().assemble(events));
    return 0;
}
