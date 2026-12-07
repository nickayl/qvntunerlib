/// @file
/// Prints the PAT, NIT, SDT and EIT of a transport stream file.
/// Exit status 0 when all four were read, 1 when one is missing, 2 when the input is refused.

#include "table_probe.hpp"

#include <tsCerrReport.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <iostream>
#include <print>
#include <string_view>
#include <utility>

// The pkg-config files of TSDuck carry -std=c++20, which must not reach this build.
static_assert(__cplusplus >= 202302L, "the probe is built as C++23");

namespace {

constexpr std::array<std::pair<std::string_view, int>, 5> log_levels{{
    {"trace", ts::Severity::Debug + 1},
    {"debug", ts::Severity::Debug},
    {"info", ts::Severity::Verbose},
    {"warn", ts::Severity::Warning},
    {"error", ts::Severity::Error},
}};

/// Writes the command line and returns the status of a refused input.
int usage()
{
    std::println(stderr, "usage: tsprobe [--log trace|debug|info|warn|error] <file.ts>");
    return 2;
}

}  // namespace

int main(int argc, char* argv[])
{
    int level = ts::Severity::Warning;
    int next = 1;
    if (argc == 4 && std::string_view(argv[1]) == "--log") {
        const auto chosen = std::ranges::find(log_levels, std::string_view(argv[2]), &std::pair<std::string_view, int>::first);
        if (chosen == log_levels.end()) {
            return usage();
        }
        level = chosen->second;
        next = 3;
    }
    if (argc != next + 1) {
        return usage();
    }

    ts::Report& log = ts::CerrReport::Instance();
    log.setMaxSeverity(level);

    const auto kinds = qvn::probe::signalled_tables();
    qvn::probe::TableProbe probe(log, kinds);
    const auto report = probe.read(argv[next]);
    if (!report) {
        return 2;
    }

    for (const std::string& table : report->tables) {
        std::println("{}", table);
    }
    for (std::string_view name : report->missing) {
        std::println("missing: {}", name);
    }
    return report->missing.empty() ? 0 : 1;
}
