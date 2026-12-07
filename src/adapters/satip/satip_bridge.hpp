#pragma once

#include "adapters/native_bridge_library.hpp"
#include "adapters/satip/satip_c.h"
#include "adapters/native_diagnostic_text.hpp"

namespace qvn::adapters {

/// @brief Resolves the two roles of the SAT>IP C ABI and retains their module.
class SatIpBridge final {
public:
    SatIpBridge()
    {
#define QVN_RESOLVE(name) name = library_.load<decltype(name)>("qvn_si_" #name)
        QVN_RESOLVE(client_create);
        QVN_RESOLVE(client_destroy);
        QVN_RESOLVE(client_present);
        QVN_RESOLVE(client_start);
        QVN_RESOLVE(client_packets);
        QVN_RESOLVE(client_signal);
        QVN_RESOLVE(client_stop);
        QVN_RESOLVE(server_create);
        QVN_RESOLVE(server_start);
        QVN_RESOLVE(server_stop);
        QVN_RESOLVE(server_destroy);
        QVN_RESOLVE(last_error);
#undef QVN_RESOLVE
    }
#define QVN_PROC(name) decltype(&qvn_si_##name) name = nullptr
    QVN_PROC(client_create);
    QVN_PROC(client_destroy);
    QVN_PROC(client_present);
    QVN_PROC(client_start);
    QVN_PROC(client_packets);
    QVN_PROC(client_signal);
    QVN_PROC(client_stop);
    QVN_PROC(server_create);
    QVN_PROC(server_start);
    QVN_PROC(server_stop);
    QVN_PROC(server_destroy);
    QVN_PROC(last_error);
#undef QVN_PROC

    /// @brief Reads the safe diagnostic of one handle or the caller-thread create operation.
    [[nodiscard]] std::string diagnostic(qvn_si_client* client, qvn_si_server* server) const
    {
        return NativeDiagnosticText().read([&](char* bytes, std::uint64_t capacity) {
            return last_error(client, server, bytes, capacity);
        });
    }

private:
    NativeBridgeLibrary library_{L"qvn_satip_bridge.dll", "qvn_satip_bridge.dll", QVN_SI_ABI_VERSION, "qvn_si_version"};
};

} // namespace qvn::adapters
