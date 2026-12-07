/// @file
/// Runs std::expected, the C++23 range adaptors and std::jthread in a program that also loads TSDuck.
/// Exit status 0 when every check holds.

#include <tsVersionInfo.h>

#include <atomic>
#include <expected>
#include <print>
#include <ranges>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

static_assert(__cplusplus >= 202302L, "the check is built as C++23");

namespace {

/// @return The value, or the reason it is refused.
std::expected<int, std::string> positive(int value)
{
    if (value <= 0) {
        return std::unexpected("not positive");
    }
    return value;
}

/// @return True when transform, and_then and error behave as specified.
bool expected_holds()
{
    const auto doubled = positive(21).transform([](int value) { return value * 2; });
    const auto refused = positive(-1).and_then(positive);
    return doubled == 42 && !refused && refused.error() == "not positive";
}

/// @return True when zip, filter, transform and to compose.
bool ranges_hold()
{
    const std::vector<int> pids{0, 16, 17, 18};
    const std::vector<std::string> names{"PAT", "NIT", "SDT", "EIT"};
    const auto dvb = std::views::zip(pids, names)
        | std::views::filter([](const auto& entry) { return std::get<0>(entry) >= 16; })
        | std::views::transform([](const auto& entry) { return std::get<1>(entry); })
        | std::ranges::to<std::vector>();
    return dvb == std::vector<std::string>{"NIT", "SDT", "EIT"};
}

/// @return True when destroying a jthread stops and joins it.
bool jthread_holds()
{
    std::atomic<bool> stopped = false;
    {
        const std::jthread worker([&stopped](std::stop_token token) {
            while (!token.stop_requested()) {
                std::this_thread::yield();
            }
            stopped = true;
        });
    }
    // The destructor requested the stop and joined.
    return stopped;
}

}  // namespace

int main()
{
    const bool expected = expected_holds();
    const bool ranges = ranges_hold();
    const bool jthread = jthread_holds();
    std::println("TSDuck {}", ts::VersionInfo::GetVersion().toUTF8());
    std::println("__cplusplus {}, std::expected {}, ranges {}, std::jthread {}", __cplusplus, expected, ranges, jthread);
    return expected && ranges && jthread ? 0 : 1;
}
