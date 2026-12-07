#include <atomic>
#include <sstream>

#include <catch2/catch_test_macros.hpp>

#include "host/host_lifecycles.hpp"

TEST_CASE("A console stops on a signalled flag", "[host][lifecycle]")
{
    std::atomic_bool flag = false;
    qvn::host::ConsoleLifecycle console(flag);
    CHECK_FALSE(console.stop_requested());
    console.ready({1, 5004, 5005});
    flag.store(true);
    CHECK(console.stop_requested());
}

TEST_CASE("A child refuses a zero or unrelated parent", "[host][lifecycle]")
{
    const std::atomic_bool flag = false;
    std::ostringstream output;
    CHECK_FALSE(qvn::host::ChildLifecycle::watch(0, flag, output).has_value());
    CHECK_FALSE(qvn::host::ChildLifecycle::watch(UINT32_MAX, flag, output).has_value());
    CHECK(output.str().empty());
}
