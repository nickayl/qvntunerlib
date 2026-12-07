# SAT>IP client

| Point | Contract |
|---|---|
| Dependency | Unmodified LIVE555 2026.11.27, official static vcpkg port; absent package leaves a named not-built backend. |
| Wire | SES SETUP returns com.ses.streamID; LIVE555 RTSPClient.cpp:1888 rewrites the base URL. PLAY and TEARDOWN use the returned stream ID. |
| Carrier query | Partial SES 1.2.2 §3.5.11: exact known fields, DVB-S fixed QPSK/0.35/off, no invented modulation/FEC/roll-off/pilots. Full satellite and terrestrial tuning descriptors remain a domain step. A server refusal is named. |
| Media | One explicit server, one conservative local tuner; RTP unicast MP2T, SES1 RTCP signal announcements, no receiver reports, bounded setup/play/lock/teardown and OPTIONS keepalive. |
| Proof | Loopback RTSP/RTP/RTCP peer only; no physical server or cross-server tuning proof. |

`satip` is a default vcpkg feature. A toolchain without the package does not register the backend: `--backend satip` then returns exit code 2 and logs `unknown backend: satip (this build holds: ...)`, as covered by the host catalogue's exact-name refusal case. With LIVE555 installed, `qvn_satip_tests` exercises carrier queries, SES1 readings and the loopback RTSP and media session. Windows app-local staging also needs the linked OpenSSL runtime DLLs.

Specification: [SES SAT>IP 1.2.2](https://www.vdr-portal.de/index.php?attachment%2F49142-satip-specification-version-1-2-2-pdf%2F=), §§3.5.11 and 3.5.15.
Source archive: [LIVE555 2026.11.27](https://src.rrz.uni-hamburg.de/files/src/live555/live.2026.11.27.tar.gz), SHA-512 `e347f3170560652d3ed155eaa35e671f4a9f0b68043f366cb87d7a8876175f001a1015a785d22dd8906f0d77257b97314452ff86c478cf75239ad2c11cd25864` (matches the pinned vcpkg port); build from the pinned manifest and the standard CMake presets to relink.
