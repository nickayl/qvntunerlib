#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <spdlog/logger.h>

#include "host/sentry_sink_factory.hpp"
#include "host/sentry_telemetry.hpp"

namespace {
struct CapturedEnvelopes {
    std::mutex mutex;
    std::string bytes;
};
void capture(sentry_envelope_t* envelope, void* context)
{
    auto& captured = *static_cast<CapturedEnvelopes*>(context);
    std::size_t length{};
    char* bytes = sentry_envelope_serialize(envelope, &length);
    if (bytes) {
        const std::scoped_lock lock(captured.mutex);
        captured.bytes.append(bytes, length);
        sentry_free(bytes);
    }
    sentry_envelope_free(envelope);
}
}

TEST_CASE("Without an explicit DSN no telemetry session is initialized", "[host][sentry]")
{
    const auto disabled = qvn::host::SentrySinkFactory().open({}, {});
    REQUIRE(disabled.has_value());
    CHECK_FALSE(static_cast<bool>(*disabled));
    CHECK_FALSE(sentry_is_enabled());
}

TEST_CASE("Actual SDK log and event envelopes contain only sanitized condition IDs", "[host][sentry]")
{
    namespace fs = std::filesystem;
    auto folder = fs::temp_directory_path() / ("qvn-sentry-fixture-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    REQUIRE(fs::create_directory(folder));
    CapturedEnvelopes captured;
    auto* transport = sentry_transport_new(&capture);
    REQUIRE(transport != nullptr);
    sentry_transport_set_state(transport, &captured);
    {
        auto telemetry = qvn::host::SentryTelemetry::open("https://public@example.invalid/1", folder, true, transport);
        REQUIRE(telemetry.has_value());
        (*telemetry)->report(qvn::application::TelemetryLevel::warning, "path/PRIVATE_SITE_FIXTURE", "private payload");
        (*telemetry)->report(qvn::application::TelemetryLevel::error, "PRIVATE SITE FIXTURE", "private payload");
        (*telemetry)->report(qvn::application::TelemetryLevel::warning, std::string(300, 'q'), "private payload");
        auto user = sentry_value_new_object();
        sentry_value_set_by_key(user, "username", sentry_value_new_string("PRIVATE_USER_FIXTURE"));
        sentry_set_user(user);
        auto context = sentry_value_new_object();
        sentry_value_set_by_key(context, "hostname", sentry_value_new_string("PRIVATE_HOST_FIXTURE"));
        sentry_set_context("device", context);
        sentry_set_tag("lease", "PRIVATE_LEASE_FIXTURE");
        sentry_set_trace("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbb");
        auto sink = std::make_shared<qvn::host::SentryLogSink>(std::move(*telemetry));
        spdlog::logger logger("PRIVATE_HOST_FIXTURE", sink);
        logger.log(spdlog::source_loc("C:/Users/PRIVATE_USER_FIXTURE/fixture.cpp", 14, "example"), spdlog::level::warn,
            "PRIVATE_TOKEN_FIXTURE PRIVATE_LEASE_FIXTURE /private/file/path");
        logger.log(spdlog::source_loc("C:/Users/PRIVATE_USER_FIXTURE/fixture.cpp", 15, "example"), spdlog::level::err,
            "PRIVATE_HOST_FIXTURE PRIVATE_TOKEN_FIXTURE");
        logger.log(spdlog::source_loc("C:/Users/PRIVATE_USER_FIXTURE/fixture.cpp", 16, "example"), spdlog::level::info, "PRIVATE_INFO_FIXTURE");
        static_cast<void>(sentry_log(SENTRY_LEVEL_WARNING, "unapproved PRIVATE_TOKEN_FIXTURE", sentry_value_new_null()));
        static_cast<void>(sentry_capture_event(sentry_value_new_message_event(SENTRY_LEVEL_ERROR, "unapproved", "PRIVATE_TOKEN_FIXTURE")));
    }
    CHECK_FALSE(sentry_is_enabled());
    CHECK_FALSE(fs::exists(folder));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("\"type\":\"log\""));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("\"type\":\"event\""));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("qvntuner condition "));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("qvntuner condition fixture.cpp:14"));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("qvntuner condition fixture.cpp:15"));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("qvntuner condition unlocated"));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("qvntuner@0.1.0+"));
    CHECK_THAT(captured.bytes, Catch::Matchers::ContainsSubstring("environment"));
    for (const std::string_view forbidden : {"PRIVATE_USER_FIXTURE", "PRIVATE_HOST_FIXTURE", "PRIVATE_LEASE_FIXTURE", "PRIVATE_TOKEN_FIXTURE", "PRIVATE_INFO_FIXTURE", "PRIVATE_SITE_FIXTURE", "PRIVATE SITE FIXTURE", "C:/Users", "/private/file/path", "minidump", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbb", "qqqqqqqqqqqqqqqqqqqq"}) {
        INFO(forbidden);
        CHECK(captured.bytes.find(forbidden) == std::string::npos);
    }
}
