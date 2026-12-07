// Scans the carriers named on the command line with one tuner and prints the numbered line-up.

#include <charconv>
#include <chrono>
#include <deque>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>

#include "adapters/tsduck/tsduck_tuner.hpp"
#include "application/scan_use_case.hpp"

using namespace qvn;

int main(int argc, char* argv[])
{
    if (argc < 3) {
        std::cerr << "usage: qvn_tuner_probe <device> <hertz>...\n";
        return 2;
    }

    std::deque<domain::TerrestrialMultiplex> owned;
    std::vector<const domain::Multiplex*> carriers;
    for (int index = 2; index < argc; ++index) {
        const std::string_view text(argv[index]);
        std::uint64_t hertz = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), hertz);
        const auto frequency = domain::Frequency::from_hertz(hertz);
        if (parsed.ec != std::errc() || parsed.ptr != text.data() + text.size() || !frequency) {
            std::cerr << "not a broadcast frequency in hertz: " << text << '\n';
            return 2;
        }
        owned.emplace_back(*frequency, 8'000'000u, std::nullopt);
    }
    for (const auto& multiplex : owned) {
        carriers.push_back(&multiplex);
    }

    adapters::TsduckTuner tuner(argv[1], std::chrono::seconds(8));
    const application::ChannelNumbering numbering;
    const application::ScanUseCase scan(numbering, [] { std::this_thread::sleep_for(std::chrono::seconds(4)); });
    const auto report = scan.scan(tuner, carriers, [](const application::ScanProgress& step) {
        std::cout << step.asked << " of " << step.total << " carriers, " << step.services << " services\n";
    });

    for (const auto& given : report.services) {
        std::cout << given.number << '\t' << given.service.name << '\t' << given.service.transport_stream << '/'
                  << given.service.service.value() << '\n';
    }
    for (const auto& skipped : report.skipped) {
        std::cout << "skipped " << skipped.multiplex.frequency.hertz() << ": " << application::code_of(skipped.reason) << '\n';
    }
    if (!tuner.last_failure().empty()) {
        std::cout << "last failure: " << tuner.last_failure() << '\n';
    }
    return report.interrupted ? 1 : 0;
}