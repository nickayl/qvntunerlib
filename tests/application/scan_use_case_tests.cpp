#include <deque>
#include <initializer_list>
#include <map>
#include <span>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "application/scan_use_case.hpp"
#include "application/european_band_plan.hpp"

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

namespace {

std::shared_ptr<const qvn::domain::Multiplex> terrestrial(std::uint64_t hertz, qvn::domain::TerrestrialGeneration generation)
{
    return std::make_shared<TerrestrialMultiplex>(Frequency::from_hertz(hertz).value(), 8'000'000u, std::nullopt, generation);
}

class GenerationTuner final : public Tuner {
public:
    explicit GenerationTuner(qvn::domain::TerrestrialGeneration accepted) : accepted_(accepted) {}

    std::expected<void, TunerError> tune(const qvn::domain::Multiplex& mux) override
    {
        const auto identity = MultiplexKeyReader().read(mux);
        asked.push_back(identity);
        frequency_ = mux.frequency().hertz();
        if (unplug_at == frequency_) { return std::unexpected(TunerError::gone); }
        if (on_tune) { on_tune(); }
        const auto generation = dynamic_cast<const TerrestrialMultiplex&>(mux).generation();
        return generation == accepted_ ? std::expected<void, TunerError>{} : std::unexpected(TunerError::no_signal);
    }

    std::expected<std::vector<ScannedService>, TunerError> read_services() override
    {
        auto scanned = service(static_cast<std::uint16_t>(frequency_ / 1'000'000), 1, 1);
        return std::vector{scanned};
    }

    std::vector<MultiplexKey> asked;
    std::optional<std::uint64_t> unplug_at;
    std::function<void()> on_tune;

private:
    qvn::domain::TerrestrialGeneration accepted_;
    std::uint64_t frequency_ = 0;
};

class DiscoveringTuner final : public Tuner, public CarrierDiscovery {
public:
    std::expected<void, TunerError> tune(const qvn::domain::Multiplex& mux) override
    {
        asked.push_back(MultiplexKeyReader().read(mux));
        current = terrestrial(mux.frequency().hertz(), qvn::domain::TerrestrialGeneration::second);
        return {};
    }

    std::expected<std::vector<ScannedService>, TunerError> read_services() override
    {
        return std::vector{service(static_cast<std::uint16_t>(current->frequency().hertz() / 1'000'000), 1, 1)};
    }
    std::shared_ptr<const qvn::domain::Multiplex> actual_carrier() const override { return current; }
    std::vector<std::shared_ptr<const qvn::domain::Multiplex>> discovered_carriers() const override
    {
        return asked.size() == 1 ? discoveries : std::vector<std::shared_ptr<const qvn::domain::Multiplex>>{};
    }

    std::vector<MultiplexKey> asked;
    std::vector<std::shared_ptr<const qvn::domain::Multiplex>> discoveries;

private:
    std::shared_ptr<const qvn::domain::Multiplex> current;
};

} // namespace

TEST_CASE("A band scan asks its 36 groups once and only tries the second generation after a failed lock", "[application][scan][band]")
{
    using qvn::domain::TerrestrialGeneration;
    ChannelNumbering numbering;
    ScanUseCase scanner(numbering, [] {});
    for (const auto generation : {TerrestrialGeneration::first, TerrestrialGeneration::second}) {
        auto groups = EuropeanBandPlan().groups();
        ScanCheckpoint checkpoint;
        GenerationTuner tuner(generation);
        std::vector<ScanProgress> progress;
        const auto report = scanner.scan_groups(tuner, groups, checkpoint, [&](const ScanProgress& step) { progress.push_back(step); });
        CHECK_FALSE(report.interrupted);
        CHECK(report.skipped.empty());
        CHECK(report.services.size() == 36);
        CHECK(tuner.asked.size() == (generation == TerrestrialGeneration::first ? 36 : 72));
        REQUIRE(progress.size() == 36);
        for (std::size_t at = 0; at < progress.size(); ++at) {
            CHECK(progress[at].asked == at + 1);
            CHECK(progress[at].total == 36);
        }
    }
}

TEST_CASE("A cancelled fallback and an unplug both leave the interrupted group pending", "[application][scan][band]")
{
    using qvn::domain::TerrestrialGeneration;
    ChannelNumbering numbering;
    ScanUseCase scanner(numbering, [] {});
    auto groups = EuropeanBandPlan().groups();
    ScanCheckpoint partial;
    GenerationTuner tuner(TerrestrialGeneration::second);
    bool stop = false;
    tuner.on_tune = [&] { stop = true; };
    const auto cancelled = scanner.scan_groups(tuner, groups, partial, {}, [&] { return stop; });
    CHECK(cancelled.interrupted);
    CHECK(tuner.asked.size() == 1);
    CHECK(partial.next_group == 0);

    stop = false;
    tuner.on_tune = {};
    tuner.unplug_at = 184500000;
    const auto lost = scanner.scan_groups(tuner, groups, partial, {});
    CHECK(lost.interrupted);
    CHECK(partial.next_group == 1);
    REQUIRE(lost.services.size() == 1);
    REQUIRE(lost.skipped.size() >= 1);
    CHECK(lost.skipped[0].reason == TunerError::gone);

    tuner.unplug_at.reset();
    const auto before = tuner.asked.size();
    const auto resumed = scanner.scan_groups(tuner, groups, partial, {});
    REQUIRE(tuner.asked.size() > before);
    CHECK(tuner.asked[before].frequency.hertz() == 184500000);
    CHECK_FALSE(resumed.interrupted);
    CHECK(resumed.services.size() == 36);
    CHECK(partial.next_group == 36);
}

TEST_CASE("A discovery-capable tuner extends the plan once per exact carrier and records the actual lock", "[application][scan][band]")
{
    using qvn::domain::TerrestrialGeneration;
    ChannelNumbering numbering;
    ScanUseCase scanner(numbering, [] {});
    auto first = terrestrial(546000000, TerrestrialGeneration::first);
    auto actual = terrestrial(546000000, TerrestrialGeneration::second);
    auto outside = terrestrial(698000000, TerrestrialGeneration::second);
    std::vector<CarrierAlternatives> groups{CarrierAlternatives(first, {actual})};
    DiscoveringTuner tuner;
    tuner.discoveries = {first, actual, nullptr, outside, outside};
    ScanCheckpoint checkpoint;
    std::vector<ScanProgress> steps;
    const auto report = scanner.scan_groups(tuner, groups, checkpoint, [&](const ScanProgress& step) { steps.push_back(step); });
    REQUIRE(report.services.size() == 2);
    REQUIRE(tuner.asked.size() == 2);
    CHECK(tuner.asked[0].delivery == MultiplexDelivery::dvb_t);
    CHECK(tuner.asked[1].frequency.hertz() == 698000000);
    REQUIRE(steps.size() == 2);
    CHECK(steps[0].total == 2);
    CHECK(steps[1].asked == 2);
    CHECK(report.services[0].multiplex.delivery == MultiplexDelivery::dvb_t2);
    CHECK(groups.size() == 2);
}

TEST_CASE("The discovered carrier budget is hard even when a network advertises ten thousand new candidates", "[application][scan][band]")
{
    using qvn::domain::TerrestrialGeneration;
    ChannelNumbering numbering;
    ScanUseCase scanner(numbering, [] {});
    std::vector<CarrierAlternatives> groups{CarrierAlternatives(terrestrial(546000000, TerrestrialGeneration::first))};
    DiscoveringTuner tuner;
    for (unsigned at = 0; at < 10000; ++at) {
        tuner.discoveries.push_back(terrestrial(600000000 + at * 1000, TerrestrialGeneration::second));
    }
    ScanCheckpoint checkpoint;
    const auto report = scanner.scan_groups(tuner, groups, checkpoint, {});
    CHECK(report.discovery_truncated);
    CHECK(checkpoint.discovery_limited);
    CHECK(groups.size() == 65);
    CHECK(checkpoint.next_group == groups.size());
    const auto done = scanner.scan_groups(tuner, groups, checkpoint, {});
    CHECK_FALSE(done.discovery_truncated);
}

TEST_CASE("A numbered service without a carrier is a checked refusal, not an exception", "[application][scan]")
{
    const auto missing = received_service(NumberedService{service(10, 1, 1), 1});
    REQUIRE_FALSE(missing);
    CHECK(missing.error() == ReceivedServiceError::missing_carrier);
}

TEST_CASE("An auto-detected carrier announced by its own NIT is not discovered again", "[application][scan][band]")
{
    using qvn::domain::TerrestrialGeneration;
    ChannelNumbering numbering;
    ScanUseCase scanner(numbering, [] {});
    auto first = terrestrial(546000000, TerrestrialGeneration::first);
    std::vector<CarrierAlternatives> groups{CarrierAlternatives(first)};
    DiscoveringTuner tuner;
    tuner.discoveries = {terrestrial(546000000, TerrestrialGeneration::second)};
    ScanCheckpoint checkpoint;
    const auto report = scanner.scan_groups(tuner, groups, checkpoint, {});
    CHECK(groups.size() == 1);
    CHECK(tuner.asked.size() == 1);
    REQUIRE(report.services.size() == 1);
    CHECK(report.services[0].multiplex.delivery == MultiplexDelivery::dvb_t2);
}
