#include "adapters/tsduck/tsduck_decoding.hpp"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("The proxy eagerly names a refused ABI instead of calling missing entry points", "[tsduck][proxy][refusal]")
{
    const auto decoder = qvn::adapters::TsduckDecoding::open();
    REQUIRE_FALSE(decoder.has_value());
#ifdef QVN_TD_WRONG_VERSION
    CHECK(decoder.error().find("qvn_tsduck_bridge.dll: found 1, expected 2") != std::string::npos);
#elif defined(QVN_TD_OLD_MINOR)
    CHECK(decoder.error().find("qvn_tsduck_bridge.dll: found 2.0, expected 2.1") != std::string::npos);
#else
    CHECK(decoder.error().find("qvn_tsduck_bridge.dll: unavailable, expected 2") != std::string::npos);
#endif
}
