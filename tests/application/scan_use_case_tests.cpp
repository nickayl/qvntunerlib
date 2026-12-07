#include <deque>
#include <initializer_list>
#include <map>
#include <span>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "application/scan_use_case.hpp"

using namespace qvn::application;
using qvn::domain::Frequency;
using qvn::domain::Lcn;
using qvn::domain::ServiceId;
using qvn::domain::TerrestrialMultiplex;

namespace {

MultiplexKey key(std::uint64_t hertz)
{
    return MultiplexKeyReader().read(TerrestrialMultiplex(Frequency::from_hertz(hertz).value(), 8'000'000u, std::nullopt));
}

ScannedService service(std::uint16_t stream, std::uint16_t id, int lcn)
{
    return ScannedService{1, stream, ServiceId(id), Lcn::from(lcn).value(), "service"};
}

// Owns the carriers of a case and hands the scan their addresses.
class Carriers final {
public:
    Carriers(std::initializer_list<std::uint64_t> hertz)
    {
        for (const std::uint64_t each : hertz) {
            owned_.emplace_back(Frequency::from_hertz(each).value(), 8'000'000u, std::nullopt);
        }
        for (const auto& multiplex : owned_) {
            asked_.push_back(&multiplex);
        }
    }

    [[nodiscard]] std::span<const qvn::domain::Multiplex* const> span() const { return asked_; }

private:
    std::deque<qvn::domain::TerrestrialMultiplex> owned_;
    std::vector<const qvn::domain::Multiplex*> asked_;
};

// Answers each tune from a script, carrier by carrier.
class ScriptedTuner final : public Tuner {
public:
    using Answer = std::variant<TunerError, std::vector<ScannedService>>;

    void on(std::uint64_t hertz, std::deque<Answer> answers) { script_[hertz] = std::move(answers); }

    std::expected<void, TunerError> tune(const qvn::domain::Multiplex& multiplex) override
    {
        tunes.push_back(multiplex.frequency().hertz());
        auto& answers = script_.at(multiplex.frequency().hertz());
        current_ = answers.front();
        if (answers.size() > 1) {
            answers.pop_front();
        }
        if (const auto* error = std::get_if<TunerError>(&current_)) {
            return std::unexpected(*error);
        }
        return {};
    }

    std::expected<std::vector<ScannedService>, TunerError> read_services() override
    {
        return std::get<std::vector<ScannedService>>(current_);
    }

    std::vector<std::uint64_t> tunes;

private:
    std::map<std::uint64_t, std::deque<Answer>> script_;
    Answer current_ = TunerError::no_signal;
};

struct Rig {
    ChannelNumbering numbering;
    int waits = 0;
    ScanUseCase use_case{numbering, [this] { ++waits; }};
    ScriptedTuner tuner;
};

} // namespace

TEST_CASE("A scan numbers the services of every carrier that locks and skips the silent ones", "[application][scan]")
{
    Rig rig;
    rig.tuner.on(498'000'000, {std::vector{service(10, 2, 2)}});
    rig.tuner.on(522'000'000, {TunerError::no_signal});
    rig.tuner.on(546'000'000, {std::vector{service(11, 1, 1), service(11, 3, 2)}});
    const Carriers carriers{498'000'000, 522'000'000, 546'000'000};
    std::vector<ScanProgress> progress;

    const auto report = rig.use_case.scan(rig.tuner, carriers.span(), [&](const ScanProgress& step) { progress.push_back(step); });

    REQUIRE(report.services.size() == 3);
    CHECK(report.services[0].numbered.number == 1);
    CHECK(report.services[1].numbered.service.transport_stream == 10);
    CHECK(report.services[2].numbered.number == 3);
    REQUIRE(report.skipped.size() == 1);
    CHECK(report.skipped[0].reason == TunerError::no_signal);
    CHECK_FALSE(report.interrupted);
    REQUIRE(progress.size() == 3);
    CHECK(progress[1].asked == 2);
    CHECK(progress[1].services == 1);
    CHECK(progress[2].total == 3);
    CHECK(rig.waits == 0);
}

TEST_CASE("A busy tuner is asked again after a wait, and its carrier is still read", "[application][scan]")
{
    Rig rig;
    rig.tuner.on(546'000'000, {TunerError::busy, TunerError::busy, std::vector{service(11, 1, 1)}});
    const Carriers carriers{546'000'000};

    const auto report = rig.use_case.scan(rig.tuner, carriers.span(), {});

    CHECK(report.services.size() == 1);
    CHECK(report.skipped.empty());
    CHECK(rig.waits == 2);
    CHECK(rig.tuner.tunes.size() == 3);
}

TEST_CASE("A tuner that stays busy costs its carrier alone, after a bounded number of tries", "[application][scan]")
{
    Rig rig;
    rig.tuner.on(546'000'000, {TunerError::busy});
    rig.tuner.on(562'000'000, {std::vector{service(12, 5, 5)}});
    const Carriers carriers{546'000'000, 562'000'000};

    const auto report = rig.use_case.scan(rig.tuner, carriers.span(), {});

    CHECK(rig.tuner.tunes.size() == static_cast<std::size_t>(ScanUseCase::busy_retries) + 2);
    CHECK(rig.waits == ScanUseCase::busy_retries);
    REQUIRE(report.skipped.size() == 1);
    CHECK(report.skipped[0].reason == TunerError::busy);
    CHECK(report.services.size() == 1);
    CHECK_FALSE(report.interrupted);
}

TEST_CASE("A device unplugged mid-scan keeps what was found and names every carrier left", "[application][scan]")
{
    Rig rig;
    rig.tuner.on(498'000'000, {std::vector{service(10, 2, 2)}});
    rig.tuner.on(522'000'000, {TunerError::gone});
    rig.tuner.on(546'000'000, {std::vector{service(11, 1, 1)}});
    const Carriers carriers{498'000'000, 522'000'000, 546'000'000};
    int steps = 0;

    const auto report = rig.use_case.scan(rig.tuner, carriers.span(), [&](const ScanProgress&) { ++steps; });

    CHECK(report.interrupted);
    CHECK(report.services.size() == 1);
    REQUIRE(report.skipped.size() == 2);
    CHECK(report.skipped[1].multiplex == key(546'000'000));
    CHECK(report.skipped[1].reason == TunerError::gone);
    CHECK(rig.tuner.tunes == std::vector<std::uint64_t>{498'000'000, 522'000'000});
    CHECK(steps == 2);
}

TEST_CASE("No carrier scans nothing and calls nobody", "[application][scan]")
{
    Rig rig;

    const auto report = rig.use_case.scan(rig.tuner, {}, [](const ScanProgress&) { FAIL("no carrier was asked"); });

    CHECK(report.services.empty());
    CHECK(report.skipped.empty());
    CHECK(rig.tuner.tunes.empty());
}

TEST_CASE("Every tuner failure carries a stable code", "[application][scan]")
{
    CHECK(code_of(TunerError::busy) == "tuner.busy");
    CHECK(code_of(TunerError::no_signal) == "tuner.no_signal");
    CHECK(code_of(TunerError::gone) == "tuner.gone");
}
TEST_CASE("Each service of a scan names the multiplex it was read from", "[application][scan]")
{
    Rig rig;
    rig.tuner.on(498'000'000, {std::vector{service(10, 1, 2)}});
    rig.tuner.on(546'000'000, {std::vector{service(20, 1, 1)}});
    const Carriers carriers{498'000'000, 546'000'000};

    const auto report = rig.use_case.scan(rig.tuner, carriers.span(), {});

    REQUIRE(report.services.size() == 2);
    for (const auto& received : report.services) {
        const std::uint64_t expected = received.numbered.service.transport_stream == 10 ? 498'000'000u : 546'000'000u;
        CHECK(received.multiplex == key(expected));
    }
}

TEST_CASE("The numbered occurrence retains its own carrier even if another frequency carries that identity", "[application][scan]")
{
    Rig rig;
    auto first = service(10, 2, 20);
    first.name = "First frequency";
    auto second = service(10, 2, 2);
    second.name = "Second frequency";
    rig.tuner.on(498000000, {std::vector{first}});
    rig.tuner.on(546000000, {std::vector{second}});
    const Carriers carriers{498000000, 546000000};
    const auto report = rig.use_case.scan(rig.tuner, carriers.span(), {});
    REQUIRE_FALSE(report.services.empty());
    for (const auto& found : report.services) {
        const auto expected = found.numbered.service.name == "First frequency" ? key(498000000) : key(546000000);
        CHECK(found.multiplex == expected);
        REQUIRE(found.numbered.service.carrier);
        CHECK(*found.numbered.service.carrier == expected);
    }
}
