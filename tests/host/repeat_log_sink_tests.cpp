#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <spdlog/formatter.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include "host/repeat_log_sink.hpp"
#include "host/log_failure_counter.hpp"

using qvn::host::RepeatGate;
using qvn::host::RepeatLogSink;
using spdlog::details::log_msg;
using namespace std::chrono_literals;

TEST_CASE("Repeat allowances are independent by source and severity and monotonic", "[host][logging]")
{
    RepeatGate gate;
    const RepeatGate::Clock::time_point start(100s);
    const log_msg first({"site.cpp", 12, "first"}, "host", spdlog::level::warn, "warning one");
    const log_msg other_text({"site.cpp", 12, "first"}, "host", spdlog::level::warn, "different warning value");
    for (unsigned i = 0; i < RepeatGate::limit; ++i) { CHECK(gate.allow(first, start)); }
    CHECK_FALSE(gate.allow(other_text, start + 59s));
    CHECK_FALSE(gate.allow(other_text, start - 5s));
    CHECK(gate.allow(log_msg({"site.cpp", 13, "second"}, "host", spdlog::level::warn, "another site"), start));
    CHECK(gate.allow(log_msg({"site.cpp", 12, "first"}, "host", spdlog::level::err, "error"), start));
    CHECK(gate.allow(other_text, start + 60s));
    CHECK(gate.allow(other_text, start + 24h));
}

TEST_CASE("Unlocated logs cannot bypass the cap by changing text or creating unlimited sites", "[host][logging]")
{
    RepeatGate gate;
    const auto now = RepeatGate::Clock::time_point(1s);
    for (unsigned i = 0; i < RepeatGate::limit; ++i) { CHECK(gate.allow(log_msg("host", spdlog::level::warn, "one"), now)); }
    CHECK_FALSE(gate.allow(log_msg("host", spdlog::level::warn, "another"), now));
    CHECK(gate.allow(log_msg("different", spdlog::level::warn, "another"), now));
    RepeatGate bounded;
    for (std::size_t i = 0; i < RepeatGate::maximum_sites; ++i) {
        CHECK(bounded.allow(log_msg({"fixture.cpp", static_cast<int>(i + 1), "sample"}, "host", spdlog::level::info, "msg"), now));
    }
    for (unsigned i = 0; i < RepeatGate::limit; ++i) {
        CHECK(bounded.allow(log_msg({"new.cpp", static_cast<int>(i + 1), "sample"}, "host", spdlog::level::info, "msg"), now));
    }
    CHECK_FALSE(bounded.allow(log_msg({"new.cpp", 999, "sample"}, "host", spdlog::level::info, "msg"), now));
}

TEST_CASE("The concurrent sink forwards only five messages at one site and removes injected line breaks", "[host][logging]")
{
    std::ostringstream output;
    auto sink = std::make_shared<RepeatLogSink>(std::vector<spdlog::sink_ptr>{std::make_shared<spdlog::sinks::ostream_sink_mt>(output)});
    spdlog::logger logger("fixture", sink);
    logger.set_pattern("%v");
    {
        std::vector<std::jthread> writers;
        for (int id = 0; id < 8; ++id) {
            writers.emplace_back([&, id] {
                for (int at = 0; at < 100; ++at) {
                    logger.log(spdlog::source_loc("fixture.cpp", 20, "write"), spdlog::level::warn, "message {}\ninjected {}", id, at);
                }
            });
        }
    }
    const auto text = output.str();
    CHECK(std::ranges::count(text, '\n') == RepeatGate::limit);
    CHECK(text.find("\ninjected") == std::string::npos);
    logger.log(spdlog::source_loc("fixture.cpp", 21, "write"), spdlog::level::err, "{}", std::string(RepeatLogSink::maximum_payload_bytes * 2, 'x'));
    const auto bounded = output.str();
    const auto last = bounded.rfind('\n', bounded.size() - 2);
    REQUIRE(last != std::string::npos);
    const auto terminator = bounded.size() >= 2 && bounded[bounded.size() - 2] == '\r' ? 2u : 1u;
    CHECK(bounded.size() - last - 1 - terminator == RepeatLogSink::maximum_payload_bytes);
}

TEST_CASE("Rotating file output is bounded even if producers supply oversized log messages", "[host][logging]")
{
    namespace fs = std::filesystem;
    const auto folder = fs::temp_directory_path() / ("qvn-log-" + std::to_string(RepeatGate::Clock::now().time_since_epoch().count()));
    REQUIRE(fs::create_directory(folder));
    constexpr std::size_t size = 5 * 1024 * 1024;
    constexpr std::size_t archives = 3;
    {
        auto rotation = std::make_shared<spdlog::sinks::rotating_file_sink_mt>((folder / "qvntuner.log").string(), size, archives);
        auto sink = std::make_shared<RepeatLogSink>(std::vector<spdlog::sink_ptr>{rotation});
        spdlog::logger logger("fixture", sink);
        logger.set_pattern("%v");
        const std::string payload(RepeatLogSink::maximum_payload_bytes * 2, 'x');
        const auto messages = static_cast<int>((size / RepeatLogSink::maximum_payload_bytes + 2) * (archives + 2));
        for (int at = 1; at <= messages; ++at) {
            logger.log(spdlog::source_loc("fixture.cpp", at, "write"), spdlog::level::warn, "{}", payload);
        }
        logger.flush();
    }
    std::size_t files = 0;
    std::uintmax_t bytes = 0;
    for (const auto& file : fs::directory_iterator(folder)) {
        ++files;
        CHECK(file.file_size() <= size);
        bytes += file.file_size();
    }
    CHECK(files == archives + 1);
    CHECK(bytes <= size * (archives + 1));
    fs::remove_all(folder);
}

TEST_CASE("Renewed source windows report their suppressed messages exactly once", "[host][logging]")
{
    auto now = RepeatGate::Clock::time_point(10s);
    std::ostringstream output;
    auto capped = std::make_shared<RepeatLogSink>(std::vector<spdlog::sink_ptr>{std::make_shared<spdlog::sinks::ostream_sink_mt>(output)}, [&] { return now; });
    spdlog::logger logger("fixture", capped);
    logger.set_pattern("%v");
    const spdlog::source_loc site("fixture.cpp", 40, "warn");
    for (int i = 0; i < 1005; ++i) { logger.log(site, spdlog::level::warn, "condition"); }
    CHECK(output.str().find("suppressed") == std::string::npos);
    now += 60s;
    logger.log(site, spdlog::level::warn, "condition");
    logger.log(site, spdlog::level::warn, "again");
    const auto written = output.str();
    const auto notice = written.find("condition (1000 similar suppressed)");
    REQUIRE(notice != std::string::npos);
    CHECK(written.find("similar suppressed", notice + 35) == std::string::npos);
    CHECK(std::ranges::count(written, '\n') == 7);
}

TEST_CASE("Logger failures increment the counter without propagating and it saturates under replay", "[host][logging]")
{
    class ThrowingSink final : public spdlog::sinks::base_sink<std::mutex> {
        void sink_it_(const log_msg&) override { throw std::runtime_error("fixture confidential diagnostic"); }
        void flush_() override {}
    };
    qvn::host::LogFailureCounter<> counter;
    spdlog::logger logger("failure-fixture", std::make_shared<ThrowingSink>());
    logger.set_error_handler([&](const std::string&) noexcept { counter.record(); });
    CHECK_NOTHROW(logger.warn("one failed sink"));
    CHECK(counter.value() == 1);
    std::vector<std::jthread> producers;
    for (unsigned worker = 0; worker < 4; ++worker) {
        producers.emplace_back([&] { for (unsigned event = 0; event < 100; ++event) { counter.record(); } });
    }
    producers.clear();
    CHECK(counter.value() == 401);
    qvn::host::LogFailureCounter<std::uint8_t> saturated;
    for (unsigned event = 0; event < 300; ++event) { saturated.record(); }
    CHECK(saturated.value() == (std::numeric_limits<std::uint8_t>::max)());
    saturated.record();
    CHECK(saturated.value() == (std::numeric_limits<std::uint8_t>::max)());
}
