#pragma once

#include "../native_bridge_wire.h"

#if defined(_WIN32)
#define QVN_TD_CALL __cdecl
#if defined(QVN_TD_EXPORT)
#define QVN_TD_API __declspec(dllexport)
#else
#define QVN_TD_API
#endif
#else
#define QVN_TD_CALL
#define QVN_TD_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Version two of the TSDuck C ABI. Text and arrays are borrowed during a call only; inputs are bounded to 1 MiB of text and 128 MiB of whole 188-byte packets.
 * @details Calls on distinct handles may overlap. Calls on one handle must be serialized.
 * The tuner is created, used and destroyed on one thread. Stream stop and destruction may run
 * on a thread different from start after start returns, and join the reading thread.
 * A callback must not call operations on its own handle. */
enum : int32_t { QVN_TD_ABI_VERSION = 2, QVN_TD_ABI_MINOR = 1 };
enum : int32_t { QVN_TD_OK = 0, QVN_TD_BUSY = 1, QVN_TD_NO_SIGNAL = 2, QVN_TD_GONE = 3, QVN_TD_FAILED = 4, QVN_TD_PLP_REQUIRED = 5, QVN_TD_PLP_UNSUPPORTED = 6, QVN_TD_INVALID_REQUEST = 7 };
/** @brief Source kinds. */
enum : int32_t { QVN_TD_SOURCE_DEVICE = 0, QVN_TD_SOURCE_RECORDING = 1 };
/** @brief Satellite polarisation. */
enum : int32_t { QVN_TD_HORIZONTAL = QVN_NATIVE_HORIZONTAL, QVN_TD_VERTICAL = QVN_NATIVE_VERTICAL, QVN_TD_LEFT = QVN_NATIVE_LEFT, QVN_TD_RIGHT = QVN_NATIVE_RIGHT };
/** @brief Notices emitted without instance identifiers; stream end and failure describe reception termination. */
enum : int32_t { QVN_TD_NOTICE_BDA_UNKNOWN = 1, QVN_TD_NOTICE_BDA_UNCALIBRATED = 2, QVN_TD_NOTICE_BDA_MALFORMED = 3, QVN_TD_NOTICE_QUALITY_AVAILABLE = 4, QVN_TD_NOTICE_QUALITY_UNAVAILABLE = 5, QVN_TD_NOTICE_STREAM_ENDED = 6, QVN_TD_NOTICE_STREAM_FAILED = 7 };
/** @brief Delivery identifiers; a PLP of -1 means no selection. */
enum : int32_t { QVN_TD_TERRESTRIAL = QVN_NATIVE_TERRESTRIAL, QVN_TD_CABLE = QVN_NATIVE_CABLE, QVN_TD_SATELLITE = QVN_NATIVE_SATELLITE, QVN_TD_ATSC = QVN_NATIVE_ATSC };
/** @brief Measure units; absent means that the driver supplies no value. */
enum : int32_t { QVN_TD_ABSENT = QVN_NATIVE_ABSENT, QVN_TD_COUNTER = QVN_NATIVE_COUNTER, QVN_TD_PERCENT = QVN_NATIVE_PERCENT, QVN_TD_MILLIDECIBEL = QVN_NATIVE_MILLIDECIBEL };

typedef struct qvn_td_tuner qvn_td_tuner;
typedef struct qvn_td_stream qvn_td_stream;
typedef struct qvn_td_filter qvn_td_filter;
typedef struct qvn_td_event_reader qvn_td_event_reader;

/** @brief UTF-8 bytes, not necessarily terminated. */
typedef qvn_native_text qvn_td_text;
/** @brief Carrier parameters; polarisation 0 horizontal, 1 vertical, 2 left, 3 right. */
typedef qvn_native_carrier qvn_td_carrier;
/** @brief A service and its optional LCN (-1 when absent). */
typedef struct { uint16_t network, transport, service; int32_t lcn; qvn_td_text name; } qvn_td_service;
/** @brief A guide event; starts is Unix seconds, lasts is duration in seconds. */
typedef struct { uint16_t network, transport, service, event; int64_t starts, lasts; qvn_td_text title, description; } qvn_td_event;
/** @brief A signed signal value with its unit. */
typedef qvn_native_measure qvn_td_measure;
/** @brief A signal reading; locked is zero or one, quality is distinct from strength and SNR. */
typedef qvn_native_signal qvn_td_signal;

static_assert(sizeof(qvn_td_service) == 32 && offsetof(qvn_td_service, network) == 0 && offsetof(qvn_td_service, transport) == 2 &&
    offsetof(qvn_td_service, service) == 4 && offsetof(qvn_td_service, lcn) == 8 && offsetof(qvn_td_service, name) == 16, "service ABI");
static_assert(sizeof(qvn_td_event) == 56 && offsetof(qvn_td_event, network) == 0 && offsetof(qvn_td_event, transport) == 2 &&
    offsetof(qvn_td_event, service) == 4 && offsetof(qvn_td_event, event) == 6 && offsetof(qvn_td_event, starts) == 8 &&
    offsetof(qvn_td_event, lasts) == 16 && offsetof(qvn_td_event, title) == 24 && offsetof(qvn_td_event, description) == 40, "event ABI");

/** @brief Callbacks borrow their arguments only, never throw or reenter the DLL. */
typedef void (QVN_TD_CALL *qvn_td_services_cb)(void*, const qvn_td_service*);
typedef void (QVN_TD_CALL *qvn_td_device_cb)(void*, qvn_td_text, qvn_td_text, const qvn_td_text*, uint64_t, int32_t, int32_t);
typedef void (QVN_TD_CALL *qvn_td_carrier_cb)(void*, const qvn_td_carrier*);
typedef void (QVN_TD_CALL *qvn_td_notice_cb)(void*, int32_t);
typedef void (QVN_TD_CALL *qvn_td_packets_cb)(void*, const uint8_t*, uint64_t);
typedef void (QVN_TD_CALL *qvn_td_event_cb)(void*, const qvn_td_event*);
typedef void (QVN_TD_CALL *qvn_td_signal_cb)(void*, const qvn_td_signal*);
typedef void (QVN_TD_CALL *qvn_td_end_cb)(void*);

/** @brief Gets the ABI version. */
QVN_TD_API uint32_t QVN_TD_CALL qvn_td_version(void);
/** @brief Gets the additive ABI minor version. */
QVN_TD_API uint32_t QVN_TD_CALL qvn_td_minor_version(void);
/** @brief Registers future notices; null clears the receiver.
 * @details Register before opening handles, clear after joining all receivers. Notices before
 * registration are lost; registration reports the SDK quality capability. The callback may run
 * on any thread; it must not throw or reenter.
 * Replacing or clearing drains in-flight notices before returning.
 * Calling from a notice callback returns QVN_TD_INVALID_REQUEST.
 */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_set_notice_cb(void*, qvn_td_notice_cb);
/** @brief Creates a tuner on the calling thread; null on failure. Source kind selects a device or recording. */
QVN_TD_API qvn_td_tuner* QVN_TD_CALL qvn_td_tuner_create(qvn_td_text source, uint32_t wait_ms, int32_t source_kind);
/** @brief Destroys a tuner on its creating thread, closing the device. */
QVN_TD_API void QVN_TD_CALL qvn_td_tuner_destroy(qvn_td_tuner*);
/** @brief Tunes the carrier; returns a status code. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_tune(qvn_td_tuner*, const qvn_td_carrier*);
/** @brief Lists the services of the tuned carrier, synchronously. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_services(qvn_td_tuner*, void*, qvn_td_services_cb);
/** @brief Emits the current actual carrier, if known; no callback when absent. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_actual_carrier(qvn_td_tuner*, void*, qvn_td_carrier_cb);
/** @brief Emits the carriers announced by the last services read. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_discoveries(qvn_td_tuner*, void*, qvn_td_carrier_cb);
/** @brief Borrows diagnostic text until the next tune or service read. */
QVN_TD_API qvn_td_text QVN_TD_CALL qvn_td_last_failure(qvn_td_tuner*);
/** @brief Copies the bounded diagnostic of one handle; all null selects the caller-thread create error. */
QVN_TD_API uint64_t QVN_TD_CALL qvn_td_last_error(const qvn_td_tuner*, const qvn_td_stream*, const qvn_td_filter*, const qvn_td_event_reader*, char*, uint64_t);
/** @brief Enumerates devices synchronously; USB vendor and product are -1 when absent. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_inventory(int32_t source_kind, void*, qvn_td_device_cb);
/** @brief Creates a stream; its callbacks run on the reading thread. */
QVN_TD_API qvn_td_stream* QVN_TD_CALL qvn_td_stream_create(qvn_td_text source, uint32_t wait_ms, int32_t source_kind,
    void*, qvn_td_packets_cb, qvn_td_event_cb, qvn_td_signal_cb, qvn_td_end_cb);
/** @brief Stops and destroys the stream; no more callbacks after return. */
QVN_TD_API void QVN_TD_CALL qvn_td_stream_destroy(qvn_td_stream*);
/** @brief Starts a stream, returning once tuning succeeds or fails. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_stream_start(qvn_td_stream*, const qvn_td_carrier*);
/** @brief Stops and joins the stream; no more callbacks after return. */
QVN_TD_API void QVN_TD_CALL qvn_td_stream_stop(qvn_td_stream*);
/** @brief Creates a filter of one service, null on failure. */
QVN_TD_API qvn_td_filter* QVN_TD_CALL qvn_td_filter_create(uint16_t service);
/** @brief Destroys a filter. */
QVN_TD_API void QVN_TD_CALL qvn_td_filter_destroy(qvn_td_filter*);
/** @brief Filters whole packets and emits output synchronously. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_filter_read(qvn_td_filter*, const uint8_t*, uint64_t, void*, qvn_td_packets_cb);
/** @brief Creates a stateful event reader, null on failure. */
QVN_TD_API qvn_td_event_reader* QVN_TD_CALL qvn_td_event_reader_create(void*, qvn_td_event_cb);
/** @brief Decodes events in whole packets synchronously. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_event_reader_read(qvn_td_event_reader*, const uint8_t*, uint64_t);
/** @brief Destroys an event reader. */
QVN_TD_API void QVN_TD_CALL qvn_td_event_reader_destroy(qvn_td_event_reader*);
/** @brief Decodes services from a stretch of transport packets synchronously. */
[[nodiscard]] QVN_TD_API int32_t QVN_TD_CALL qvn_td_services_read(const uint8_t*, uint64_t, void*, qvn_td_services_cb);

#ifdef __cplusplus
}
#endif
