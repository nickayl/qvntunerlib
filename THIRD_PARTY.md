# Third-party software

The tuner process uses the libraries below. The exact files in an artifact are recorded in its manifest, so the list here also tells you where to look for the source and licence if you've downloaded a binary.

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

Can you replace libhdhomerun with a different build? Yes. We build it from the unmodified upstream archive and keep it as a separate shared library beside the tuner, so an ABI-compatible replacement remains possible without rebuilding qvntuner itself. The corresponding source archive and upstream licence belong in every artifact that contains it.

LIVE555 is different in one respect: it's linked statically when SAT>IP is built, so that artifact includes the source archive and both upstream licence texts, and the public qvntunerlib source and pinned build recipe let you relink with a compatible LIVE555 build. The Windows GCC host doesn't contain SAT>IP.

TSDuck on Windows is reached through a C ABI bridge. On Unix the library is linked directly, with the runtime files that the host needs. But Sentry's optional SDK has only its transport in this build, so you won't find a crash handler in the artifact. Its licence notices accompany the SDK package.

Depending on which platform you build for, the HTTP library may use OpenSSL and the compression libraries zlib, Brotli or Zstandard, and the Windows package may also contain the GNU runtime libraries under their GCC runtime exception as well as the Microsoft Visual C++ redistributable files the C ABI DLLs need. Check the manifest before redistributing an artifact. Test dependencies don't belong in it.
