#include "host/sentry_telemetry.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <stdexcept>
#include <utility>

#include "host/sentry_sink_factory.hpp"

namespace qvn::host {
namespace {

constexpr std::string_view marker = "qvntuner condition ";
constexpr std::string_view release = "qvntuner@" QVN_VERSION "+" QVN_SOURCE_COMMIT;
constexpr std::string_view environment = std::string_view(QVN_SOURCE_COMMIT) == "dev" ? "development" : "production";

bool valid_site(std::string_view site)
{
    return !site.empty() && site.size() <= 128 && std::ranges::all_of(site, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || c == '_' || c == '.' || c == '-' || c == ':';
    });
}

std::string condition(std::string_view site)
{
    return std::format("{}{}", marker, valid_site(site) ? site : "unlocated");
}

bool approved_body(sentry_value_t value)
{
    if (sentry_value_get_type(value) != SENTRY_VALUE_TYPE_STRING) { return false; }
    const std::string_view body(sentry_value_as_string(value));
    return body.starts_with(marker) && valid_site(body.substr(marker.size()));
}

void retain(sentry_value_t to, sentry_value_t from, const char* key)
{
    const auto found = sentry_value_get_by_key(from, key);
    if (!sentry_value_is_null(found)) { sentry_value_set_by_key(to, key, sentry_value_incref(found)); }
}

sentry_value_t before_event(sentry_value_t event, sentry_hint_t*, void*)
{
    const auto message = sentry_value_get_by_key(event, "message");
    const auto body = sentry_value_get_by_key(message, "formatted");
    if (!approved_body(body)) { sentry_value_decref(event); return sentry_value_new_null(); }
    auto clean = sentry_value_new_object();
    for (const char* key : {"event_id", "timestamp"}) { retain(clean, event, key); }
    sentry_value_set_by_key(clean, "platform", sentry_value_new_string("native"));
    sentry_value_set_by_key(clean, "level", sentry_value_new_string("error"));
    sentry_value_set_by_key(clean, "release", sentry_value_new_string_n(release.data(), release.size()));
    sentry_value_set_by_key(clean, "environment", sentry_value_new_string_n(environment.data(), environment.size()));
    sentry_value_set_by_key(clean, "logger", sentry_value_new_string("qvntuner"));
    auto clean_message = sentry_value_new_object();
    sentry_value_set_by_key(clean_message, "formatted", sentry_value_incref(body));
    sentry_value_set_by_key(clean, "message", clean_message);
    auto fingerprint = sentry_value_new_list();
    sentry_value_append(fingerprint, sentry_value_incref(body));
    sentry_value_set_by_key(clean, "fingerprint", fingerprint);
    sentry_value_decref(event);
    return clean;
}

sentry_value_t before_log(sentry_value_t log, void*)
{
    const auto body = sentry_value_get_by_key(log, "body");
    if (!approved_body(body)) { sentry_value_decref(log); return sentry_value_new_null(); }
    auto clean = sentry_value_new_object();
    for (const char* key : {"body", "timestamp"}) { retain(clean, log, key); }
    sentry_value_set_by_key(clean, "level", sentry_value_new_string("warn"));
    const auto trace = sentry_uuid_new_v4();
    std::array<char, 16> bytes{};
    sentry_uuid_as_bytes(&trace, bytes.data());
    std::array<char, 32> hex{};
    constexpr std::string_view digits = "0123456789abcdef";
    for (std::size_t at = 0; at < bytes.size(); ++at) {
        const auto byte = static_cast<unsigned char>(bytes[at]);
        hex[at * 2] = digits[byte >> 4];
        hex[at * 2 + 1] = digits[byte & 0xf];
    }
    sentry_value_set_by_key(clean, "trace_id", sentry_value_new_string_n(hex.data(), hex.size()));
    auto attributes = sentry_value_new_object();
    for (const auto& [key, contents] : {std::pair{"sentry.release", release}, std::pair{"sentry.environment", environment}}) {
        auto attribute = sentry_value_new_object();
        sentry_value_set_by_key(attribute, "type", sentry_value_new_string("string"));
        sentry_value_set_by_key(attribute, "value", sentry_value_new_string_n(contents.data(), contents.size()));
        sentry_value_set_by_key(attributes, key, attribute);
    }
    sentry_value_set_by_key(clean, "attributes", attributes);
    sentry_value_decref(log);
    return clean;
}

} // namespace

SentryTelemetry::SentryTelemetry(std::filesystem::path database, bool temporary)
    : database_(std::move(database)), temporary_(temporary) {}

std::expected<std::unique_ptr<SentryTelemetry>, std::string> SentryTelemetry::open(std::string_view dsn,
    std::filesystem::path database, bool temporary, sentry_transport_t* transport)
{
    if (dsn.empty()) { return std::unexpected("Sentry DSN is empty"); }
    if (sentry_is_enabled()) { return std::unexpected("Sentry session is already initialized"); }
    auto* options = sentry_options_new();
    if (!options) { return std::unexpected("Sentry options unavailable"); }
    const auto utf8 = database.u8string();
    sentry_options_set_dsn_n(options, dsn.data(), dsn.size());
    sentry_options_set_database_path_n(options, reinterpret_cast<const char*>(utf8.data()), utf8.size());
    sentry_options_set_backend(options, nullptr);
    sentry_options_set_auto_session_tracking(options, 0);
    sentry_options_set_max_breadcrumbs(options, 0);
    sentry_options_set_attach_stacktrace(options, 0);
    sentry_options_set_send_client_reports(options, 0);
    sentry_options_set_http_retry(options, 0);
    sentry_options_set_cache_keep(options, SENTRY_CACHE_KEEP_NONE);
    sentry_options_set_shutdown_timeout(options, 1000);
    sentry_options_set_transfer_timeout(options, 1000);
    sentry_options_set_debug(options, 0);
    sentry_options_set_before_send(options, &before_event, nullptr);
    sentry_options_set_before_send_log(options, &before_log, nullptr);
    if (transport) { sentry_options_set_transport(options, transport); }
    if (sentry_init(options) != 0) { return std::unexpected("Sentry initialization failed"); }
    return std::unique_ptr<SentryTelemetry>(new SentryTelemetry(std::move(database), temporary));
}

SentryTelemetry::~SentryTelemetry()
{
    sentry_close();
    if (temporary_) {
        std::error_code ignored;
        std::filesystem::remove_all(database_, ignored);
    }
}

void SentryTelemetry::report(application::TelemetryLevel level, std::string_view site, std::string_view)
{
    const auto body = condition(site);
    switch (level) {
    case application::TelemetryLevel::warning:
        static_cast<void>(sentry_log(SENTRY_LEVEL_WARNING, body.c_str(), sentry_value_new_null()));
        return;
    case application::TelemetryLevel::error:
        static_cast<void>(sentry_capture_event(sentry_value_new_message_event(SENTRY_LEVEL_ERROR, "qvntuner", body.c_str())));
        return;
    }
}

SentryLogSink::SentryLogSink(std::unique_ptr<application::Telemetry> telemetry) : telemetry_(std::move(telemetry))
{
    set_level(spdlog::level::warn);
}

void SentryLogSink::sink_it_(const spdlog::details::log_msg& message)
{
    std::string site = "unlocated";
    if (!message.source.empty() && message.source.filename) {
        std::string_view filename(message.source.filename);
        const auto separator = filename.find_last_of("/\\");
        if (separator != std::string_view::npos) { filename.remove_prefix(separator + 1); }
        site = std::format("{}:{}", filename, message.source.line);
    }
    switch (message.level) {
    case spdlog::level::warn: telemetry_->report(application::TelemetryLevel::warning, site, {}); return;
    case spdlog::level::err:
    case spdlog::level::critical: telemetry_->report(application::TelemetryLevel::error, site, {}); return;
    case spdlog::level::trace:
    case spdlog::level::debug:
    case spdlog::level::info:
    case spdlog::level::off:
    case spdlog::level::n_levels: return;
    }
}
void SentryLogSink::flush_() {}

std::expected<spdlog::sink_ptr, std::string> SentrySinkFactory::open(std::string_view dsn, const std::filesystem::path& data) const
{
    if (dsn.empty()) { return spdlog::sink_ptr{}; }
    std::filesystem::path database;
    std::error_code error;
    const bool temporary = data.empty();
    if (temporary) {
        const auto parent = std::filesystem::temp_directory_path(error);
        if (error) { return std::unexpected("Sentry temporary directory unavailable"); }
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        database = parent / ("qvntuner-telemetry-" + std::to_string(nonce));
        if (!std::filesystem::create_directory(database, error) || error) { return std::unexpected("Sentry temporary directory could not be created"); }
    } else {
        database = data / "sentry";
        std::filesystem::create_directories(database, error);
        if (error) { return std::unexpected("Sentry data directory unavailable"); }
    }
    auto opened = SentryTelemetry::open(dsn, database, temporary);
    if (!opened) {
        if (temporary) { std::filesystem::remove_all(database, error); }
        return std::unexpected(opened.error());
    }
    return std::make_shared<SentryLogSink>(std::move(*opened));
}

} // namespace qvn::host
