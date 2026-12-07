#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Known delivery systems; a PLP of -1 means no selection. */
enum qvn_native_delivery : int32_t { QVN_NATIVE_TERRESTRIAL = 1, QVN_NATIVE_CABLE = 2, QVN_NATIVE_SATELLITE = 3, QVN_NATIVE_ATSC = 4 };
/** @brief Satellite polarisation. */
enum qvn_native_polarisation : int32_t { QVN_NATIVE_HORIZONTAL = 0, QVN_NATIVE_VERTICAL = 1, QVN_NATIVE_LEFT = 2, QVN_NATIVE_RIGHT = 3 };
/** @brief Signal units; absent means that the driver supplied no value. */
enum qvn_native_unit : int32_t { QVN_NATIVE_ABSENT = -1, QVN_NATIVE_COUNTER = 0, QVN_NATIVE_PERCENT = 1, QVN_NATIVE_MILLIDECIBEL = 2 };

/** @brief Borrowed UTF-8 bytes. */
typedef struct { const char* data; uint64_t size; } qvn_native_text;
/** @brief Carrier parameters in fixed-width fields. */
typedef struct { uint64_t hz; uint32_t bandwidth, symbol_rate; int32_t delivery, plp, polarisation, second_generation; } qvn_native_carrier;
/** @brief A signed signal value and its unit. */
typedef struct { int64_t value; int32_t unit; } qvn_native_measure;
/** @brief A signal reading, with strength, signal-to-noise ratio and quality independently reported. */
typedef struct { int32_t locked; qvn_native_measure strength, ratio, quality; } qvn_native_signal;

static_assert(sizeof(qvn_native_text) == 16 && offsetof(qvn_native_text, data) == 0 && offsetof(qvn_native_text, size) == 8, "text ABI");
static_assert(sizeof(qvn_native_carrier) == 32 && offsetof(qvn_native_carrier, hz) == 0 &&
    offsetof(qvn_native_carrier, bandwidth) == 8 && offsetof(qvn_native_carrier, symbol_rate) == 12 &&
    offsetof(qvn_native_carrier, delivery) == 16 && offsetof(qvn_native_carrier, plp) == 20 &&
    offsetof(qvn_native_carrier, polarisation) == 24 && offsetof(qvn_native_carrier, second_generation) == 28, "carrier ABI");
static_assert(sizeof(qvn_native_measure) == 16 && offsetof(qvn_native_measure, value) == 0 && offsetof(qvn_native_measure, unit) == 8, "measure ABI");
static_assert(sizeof(qvn_native_signal) == 56 && offsetof(qvn_native_signal, locked) == 0 &&
    offsetof(qvn_native_signal, strength) == 8 && offsetof(qvn_native_signal, ratio) == 24 &&
    offsetof(qvn_native_signal, quality) == 40, "signal ABI");

#ifdef __cplusplus
}
#endif
