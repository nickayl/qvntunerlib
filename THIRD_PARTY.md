# Third-party software

The artifact manifest lists the delivered files and SHA-256 checksums. Required corresponding source and licence texts accompany each artifact.

| Component | Licence | Use |
|---|---|---|
| [TSDuck](https://tsduck.io) 3.45 | BSD-2-Clause | tuner access, programme tables, service filter |
| [libhdhomerun](https://download.silicondust.com/hdhomerun/libhdhomerun_20261204.tgz) 20261204 | LGPL-2.1-or-later | network tuner reception |
| [LIVE555](https://download.live555.com/live.2026.11.27.tar.gz) 2026.11.27 | LGPL-3.0-or-later | SAT>IP RTSP/RTP/RTCP reception |
| [cpp-httplib](https://github.com/yhirose/cpp-httplib) 0.70.0 | MIT | HTTP frontends |
| [spdlog](https://github.com/gabime/spdlog) 1.17 and [fmt](https://github.com/fmtlib/fmt) 12.2 | MIT | logging |
| [JSON for Modern C++](https://github.com/nlohmann/json) 3.12 | MIT | versioned line-up storage and tests |
| [Sentry Native](https://github.com/getsentry/sentry-native) 0.17.7 | MIT, Apache-2.0, BSD-3-Clause, ICU | optional transport-only diagnostics |
| [OpenSSL](https://www.openssl.org/) | Apache-2.0 | TLS runtime |
| [Catch2](https://github.com/catchorg/Catch2) 3.16 | BSL-1.0 | tests only |

libhdhomerun is dynamically linked from the unmodified upstream archive. An ABI-compatible replacement does not require recompiling qvntuner. Artifacts include the corresponding source and upstream licence.

LIVE555 is statically linked into the native host on Unix and the MSVC SAT>IP bridge on Windows. Artifacts include the pinned corresponding source and both upstream licence texts. The public qvntunerlib source and build recipe permit relinking with a compatible LIVE555 build.

TSDuck is accessed through a C ABI bridge on Windows and linked directly on Unix. Sentry includes transport only; no crash handler is delivered. Its licence notices accompany the SDK.

Platform-dependent runtime dependencies include OpenSSL, zlib, Brotli, Zstandard, GNU runtime libraries under the GCC Runtime Library Exception and Microsoft Visual C++ redistributables. Test dependencies are excluded from delivery artifacts.
