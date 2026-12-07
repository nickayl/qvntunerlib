#include "adapters/bda/bda_vendor_extensions.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace qvn;

TEST_CASE("The BDA registry matches exact hexadecimal VID and PID pairs, warns once for unknown devices", "[bda]")
{
    std::vector<adapters::BdaNotice> notices;
    adapters::BdaVendorExtensions registry([&](adapters::BdaNotice notice) { notices.push_back(notice); });
    for (const auto path : {"\\?\\usb#VID_2040&PID_8268&mi_00#instance", "usb#vid_2040&pid_8268#another"}) {
        const auto extension = registry.open(path, [] { return std::optional(application::SignalReading{true, {}, {}, {}}); });
        const auto reading = extension->measure();
        REQUIRE(reading);
        CHECK(reading->locked);
        CHECK_FALSE(reading->strength);
        CHECK_FALSE(reading->noise_ratio);
        CHECK_FALSE(extension->select(domain::Plp::from(0).value()));
    }
    CHECK(notices == std::vector{adapters::BdaNotice::uncalibrated_measure});
    for (const auto path : {"usb#vid_2040&pid_82680", "no identifiers", "usb#vid_2040&pid_xxxx"}) {
        const auto fallback = registry.open(path, [] { return std::optional(application::SignalReading{false, {}, {}, {}}); });
        const auto reading = fallback->measure();
        REQUIRE(reading);
        CHECK_FALSE(reading->locked);
        CHECK_FALSE(reading->strength);
        CHECK_FALSE(reading->noise_ratio);
    }
    CHECK(notices == std::vector{adapters::BdaNotice::uncalibrated_measure, adapters::BdaNotice::malformed_id, adapters::BdaNotice::unknown_device});
    CHECK_FALSE(registry.open("usb#vid_2040&pid_8269", [] { return std::optional<application::SignalReading>{}; })->measure());
    CHECK(notices.size() == 4);
    CHECK(notices.back() == adapters::BdaNotice::unknown_device);
}

TEST_CASE("An absent lock is not converted to a false measurement and callback registration does not replay notices", "[bda]")
{
    adapters::BdaVendorExtensions registry;
    auto first = registry.open("usb#vid_2040&pid_8268", [] { return std::optional<application::SignalReading>{}; });
    CHECK_FALSE(first->measure());
    int calls = 0;
    registry.set_notice([&](adapters::BdaNotice) { ++calls; });
    CHECK(calls == 0);
    (void)registry.open("usb#vid_2040&pid_8268", [] { return std::optional(application::SignalReading{true, {}, {}, {}}); });
    CHECK(calls == 0);
    (void)registry.open("usb#vid_0001&pid_0002", [] { return std::optional(application::SignalReading{true, {}, {}, {}}); });
    CHECK(calls == 1);
    registry.set_notice({});
    (void)registry.open("usb#vid_0001&pid_0003", [] { return std::optional(application::SignalReading{true, {}, {}, {}}); });
    CHECK(calls == 1);
}

TEST_CASE("USB model identifiers are exact, case-insensitive, and exclude revision suffixes", "[bda]")
{
    std::vector<adapters::BdaNotice> notices;
    adapters::BdaVendorExtensions registry([&](adapters::BdaNotice notice) { notices.push_back(notice); });
    const auto known = registry.identify("USB#VID_2040&PID_8268&REV_0100#device");
    REQUIRE(known);
    CHECK(known->vendor == 0x2040);
    CHECK(known->product == 0x8268);
    const auto pci = registry.identify("PCI#VEN_1234&DEV_5678");
    CHECK_FALSE(pci);
    CHECK(notices.empty());
    CHECK_FALSE(registry.identify("USB#VID_2040&PID_826X"));
    CHECK_FALSE(registry.identify("USB#VID_2040&PID_82680"));
    CHECK(notices == std::vector{adapters::BdaNotice::malformed_id});
}

TEST_CASE("A reported quality percentage is preserved without trusting raw BDA power or SNR", "[bda]")
{
    adapters::BdaVendorExtensions registry;
    const auto extension = registry.open("USB#VID_2040&PID_8268", [] {
        return std::optional(application::SignalReading{true,
            application::SignalMeasure{55, application::SignalUnit::millidecibel},
            application::SignalMeasure{21, application::SignalUnit::percent},
            application::SignalMeasure{18, application::SignalUnit::percent}});
    });
    const auto measured = extension->measure();
    REQUIRE(measured);
    CHECK(measured->locked);
    CHECK_FALSE(measured->strength);
    CHECK_FALSE(measured->noise_ratio);
    REQUIRE(measured->quality);
    CHECK(measured->quality->value == 18);
    CHECK(measured->quality->unit == application::SignalUnit::percent);
}

TEST_CASE("Out-of-range or differently labelled quality is absent, never clamped", "[bda]")
{
    adapters::BdaVendorExtensions registry;
    for (const auto measure : {application::SignalMeasure{-1, application::SignalUnit::percent},
        application::SignalMeasure{101, application::SignalUnit::percent},
        application::SignalMeasure{20, application::SignalUnit::millidecibel}}) {
        const auto extension = registry.open("USB#VID_2040&PID_8268", [measure] {
            return std::optional(application::SignalReading{true, {}, {}, measure});
        });
        const auto result = extension->measure();
        REQUIRE(result);
        CHECK_FALSE(result->quality);
    }
}
