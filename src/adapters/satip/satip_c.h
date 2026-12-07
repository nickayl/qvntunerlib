#pragma once

#include "adapters/native_bridge_wire.h"

#if defined(_WIN32)
#define QVN_SI_CALL __cdecl
#if defined(QVN_SI_EXPORT)
#define QVN_SI_API __declspec(dllexport)
#else
#define QVN_SI_API
#endif
#else
#define QVN_SI_CALL
#define QVN_SI_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Version one of the SAT>IP C ABI. Handles never cross allocator boundaries; callbacks borrow bytes and must not throw. */
enum : int32_t { QVN_SI_ABI_VERSION = 1 };
enum : int32_t { QVN_SI_OK = 0, QVN_SI_BUSY = 1, QVN_SI_NO_SIGNAL = 2, QVN_SI_GONE = 3, QVN_SI_FAILED = 4,
    QVN_SI_PLP_REQUIRED = 5, QVN_SI_PLP_UNSUPPORTED = 6, QVN_SI_IDLE = 7, QVN_SI_SOURCE_ENDED = 8, QVN_SI_TOO_SLOW = 9, QVN_SI_INVALID_REQUEST = 10, QVN_SI_INTERNAL_FAILURE = 11 };
/** @brief Asynchronous internal frontend failure notice. */
enum : int32_t { QVN_SI_NOTICE_INTERNAL_FAILURE = 100 };
typedef struct qvn_si_client qvn_si_client;
typedef struct qvn_si_server qvn_si_server;

/** @brief Supplies whole 188-byte packets during a call. */
typedef void (QVN_SI_CALL *qvn_si_packets_cb)(void*, const uint8_t*, uint64_t);
/** @brief Opens a raw multiplex viewer; a successful callback owns one stream handle. */
typedef int32_t (QVN_SI_CALL *qvn_si_open_cb)(void*, const qvn_native_carrier*, void**, uint64_t*);
/** @brief Reads the next whole-packet batch without blocking. */
typedef int32_t (QVN_SI_CALL *qvn_si_read_cb)(void*, void*, qvn_si_packets_cb, void*);
/** @brief Releases the viewer handle. */
typedef void (QVN_SI_CALL *qvn_si_close_cb)(void*, void*);
/** @brief Reads the tuner signal, or QVN_SI_GONE when absent. */
typedef int32_t (QVN_SI_CALL *qvn_si_signal_cb)(void*, uint64_t, qvn_native_signal*);
/** @brief Callback roles; the context must outlive server stop and destruction. */
/** @brief Receives a bounded asynchronous bridge diagnostic; data is borrowed during the callback. */
typedef void (QVN_SI_CALL *qvn_si_notice_cb)(void*, int32_t, qvn_native_text);
typedef struct { void* context; qvn_si_open_cb open; qvn_si_read_cb read; qvn_si_close_cb close; qvn_si_signal_cb signal; qvn_si_notice_cb notice; } qvn_si_callbacks;

static_assert(sizeof(qvn_si_callbacks) == 48 && offsetof(qvn_si_callbacks, context) == 0 &&
    offsetof(qvn_si_callbacks, open) == 8 && offsetof(qvn_si_callbacks, read) == 16 &&
    offsetof(qvn_si_callbacks, close) == 24 && offsetof(qvn_si_callbacks, signal) == 32 &&
    offsetof(qvn_si_callbacks, notice) == 40, "callback ABI");

/** @brief Reads the bridge version. */
QVN_SI_API uint32_t QVN_SI_CALL qvn_si_version(void);
/** @brief Creates a session for a bounded UTF-8 RTSP source and wait in milliseconds. */
QVN_SI_API qvn_si_client* QVN_SI_CALL qvn_si_client_create(qvn_native_text source, uint64_t index, uint64_t wait_ms);
/** @brief Releases a session and its reception. */
QVN_SI_API void QVN_SI_CALL qvn_si_client_destroy(qvn_si_client* client);
/** @brief Probes the server without tuning. */
[[nodiscard]] QVN_SI_API int32_t QVN_SI_CALL qvn_si_client_present(qvn_si_client* client);
/** @brief Tunes and waits for the announced lock. */
[[nodiscard]] QVN_SI_API int32_t QVN_SI_CALL qvn_si_client_start(qvn_si_client* client, const qvn_native_carrier* carrier);
/** @brief Returns the next packet batch through the callback. */
[[nodiscard]] QVN_SI_API int32_t QVN_SI_CALL qvn_si_client_packets(qvn_si_client* client, qvn_si_packets_cb packets, void* context);
/** @brief Reads the most recent signal. */
[[nodiscard]] QVN_SI_API int32_t QVN_SI_CALL qvn_si_client_signal(qvn_si_client* client, qvn_native_signal* reading);
/** @brief Stops reception; may be called repeatedly. */
QVN_SI_API void QVN_SI_CALL qvn_si_client_stop(qvn_si_client* client);
/** @brief Creates a server for the given viewer callbacks and tuner count. */
QVN_SI_API qvn_si_server* QVN_SI_CALL qvn_si_server_create(qvn_si_callbacks callbacks, uint64_t tuners);
/** @brief Binds the requested IPv4 port, zero for an ephemeral port. */
[[nodiscard]] QVN_SI_API int32_t QVN_SI_CALL qvn_si_server_start(qvn_si_server* server, qvn_native_text host, uint16_t port, uint16_t* bound);
/** @brief Stops serving and joins callbacks. */
QVN_SI_API void QVN_SI_CALL qvn_si_server_stop(qvn_si_server* server);
/** @brief Stops and releases the server. */
QVN_SI_API void QVN_SI_CALL qvn_si_server_destroy(qvn_si_server* server);
/** @brief Copies at most 256 diagnostic bytes; both handles null selects the caller-thread create error. */
QVN_SI_API uint64_t QVN_SI_CALL qvn_si_last_error(qvn_si_client* client, qvn_si_server* server, char* destination, uint64_t capacity);

#ifdef __cplusplus
}
#endif
