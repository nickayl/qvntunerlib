#include "adapters/native_status_map.hpp"
#include "adapters/tsduck/tsduck_status.hpp"

#include <array>
#include <cstdint>
#include <utility>
#include <catch2/catch_test_macros.hpp>

namespace {
enum Wire : std::int32_t { first = 1, second = 2 };
enum class Result { one, two, failure };
constexpr std::array mapping{std::pair{first, Result::one}, std::pair{second, Result::two}};
constexpr std::array reverse{std::pair{Result::one, first}, std::pair{Result::two, second}};
template<typename Key, typename Value>
concept Mappable = requires(std::array<std::pair<Key, Value>, 1> table, Key key, Value fallback) {
    qvn::adapters::map_status(table, key, fallback, [](Key) {});
};
static_assert(qvn::adapters::StatusEnum<Wire>);
static_assert(!qvn::adapters::StatusEnum<int>);
static_assert(qvn::adapters::ScopedStatus<Result>);
static_assert(!qvn::adapters::ScopedStatus<Wire>);
static_assert(Mappable<Wire, Result>);
static_assert(Mappable<Result, Wire>);
static_assert(!Mappable<int, Result>);
static_assert(!Mappable<Result, int>);
static_assert(!Mappable<Wire, Wire>);
static_assert(!Mappable<int, int>);
static_assert(qvn::adapters::map_status(mapping, second, Result::failure, [](Wire) {}) == Result::two);
static_assert(qvn::adapters::map_status(reverse, Result::one, first, [](Result) {}) == first);
}

TEST_CASE("Unknown native status reports exactly once and retains the fallback", "[adapters][status]")
{
    int calls = 0;
    Wire observed = first;
    const auto unknown = static_cast<Wire>(-1);
    const auto report = [&](Wire value) { ++calls; observed = value; };
    CHECK(qvn::adapters::map_status(mapping, first, Result::failure, report) == Result::one);
    CHECK(calls == 0);
    CHECK(qvn::adapters::map_status(mapping, unknown, Result::failure, report) == Result::failure);
    CHECK(calls == 1);
    CHECK(observed == unknown);
}

TEST_CASE("TSDuck status and notice tables preserve every defined value and refuse unknown codes", "[adapters][status]")
{
    const qvn::adapters::TsduckStatus mapper;
    using qvn::application::TunerError;
    const std::array errors{TunerError::busy, TunerError::no_signal, TunerError::gone,
        TunerError::failed, TunerError::plp_required, TunerError::plp_unsupported};
    int unknown = 0;
    for (const auto error : errors) {
        const auto written = mapper.write(error, [&](TunerError) { ++unknown; });
        CHECK(mapper.read(written, [&](int32_t) { ++unknown; }) == error);
    }
    CHECK(mapper.read(QVN_TD_INVALID_REQUEST, [&](int32_t) { ++unknown; }) == TunerError::failed);
    CHECK(mapper.read(-1, [&](int32_t) { ++unknown; }) == TunerError::failed);
    CHECK(mapper.read(INT32_MAX, [&](int32_t) { ++unknown; }) == TunerError::failed);
    CHECK(mapper.write(static_cast<TunerError>(-1), [&](TunerError) { ++unknown; }) == QVN_TD_FAILED);
    CHECK(mapper.notice(qvn::adapters::BdaNotice::malformed_id, [&](qvn::adapters::BdaNotice) { ++unknown; }) == QVN_TD_NOTICE_BDA_MALFORMED);
    CHECK(mapper.notice(static_cast<qvn::adapters::BdaNotice>(-1), [&](qvn::adapters::BdaNotice) { ++unknown; }) == -1);
    CHECK(unknown == 4);
}
