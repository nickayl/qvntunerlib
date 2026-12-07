# qvntunerlib

TV tuner access for Windows, Linux and macOS, developed by [Quven](https://quven.tv).

`qvntuner` is a C++26 process that reads TV channels and programme information from a tuner. It serves HDHomeRun-compatible channels and XMLTV programme listings, with a native HTTP interface for scanning and device information.

```sh
qvntuner --carrier 546000000 --data ./tuner-data
```

Channels are available on `127.0.0.1:5004`. The XMLTV guide is at `http://127.0.0.1:5005/api/v1/guide.xml`. Without an explicit carrier, the process scans the European VHF and UHF broadcast bands. The data directory retains the line-up across restarts. Use `--emulate <file.ts>` to receive from a transport-stream recording.

The default listener is loopback. Set `--listen 0.0.0.0` to permit network access, and enable discovery when needed. The stream port does not require authentication and must remain on a trusted network. Scan requests require an environment-provided token.

The process runs from a console, as a child of Quven, or under Windows SCM or systemd. [Host configuration](docs/host-configuration.md) documents the configuration file, service commands and data directory. The [native interface](docs/native-api.md) specifies the versioned HTTP contract. External diagnostics require an explicit Sentry DSN. The process does not upload crash dumps.

## Build

GCC 16 is the reference compiler. On Windows, TSDuck and LIVE555 use MSVC-built C ABI bridges. Build the DLLs from a Visual Studio developer prompt with `VCPKG_ROOT` configured.

```powershell
cmake --preset msvc
cmake --build --preset msvc --target qvn_tsduck_bridge qvn_satip_bridge
```

Configure GCC in MSYS2 UCRT64. Set `QVN_TSDUCK_BRIDGE_DIR` and `QVN_SATIP_BRIDGE_DIR` to their bridge output directories, and `QVN_SENTRY_PREFIX` to the MSVC vcpkg SDK prefix. Enable `QVN_SENTRY=ON` for external diagnostics. See [Linux prerequisites](docs/linux-build-prerequisites.md) for the Linux configure command.

The Windows GCC build stages its imported runtime DLLs beside the executable. The runtime-closure tests check those imports recursively with only Windows system directories on PATH.

The pinned LIVE555 source archive is in `third-party/live555`. CMake verifies its checksum and seeds the build-local vcpkg download cache.

The packaging helpers in `cmake/ci` produce a RID directory, verify its packaged executable version and write a versioned SHA-256 manifest. These are build artifacts; no release is published by the workflows. Workflow runs are manual until hosted verification succeeds. Linux x64 delivery requires the pinned Jammy builder and a glibc 2.35 symbol floor; Ubuntu 26.04 development runs do not establish that compatibility.

## Verification

- [WinTV-soloHD on Windows through TSDuck](docs/f0-field-trial.md): physical reception and guide evidence.
- Windows process tests with GCC and MSVC: recorded-stream reception, both HTTP frontends and child lifecycle.
- Linux process tests in WSL with experimental GCC 16.0.1: systemd notification, line-up restoration and shutdown.
- [TSDuck as a library on macOS](docs/macos-tsduck.md): library probe only.

Physical service-account access remains unproved for Windows LocalService and the Linux systemd dynamic account in the video group. Native reception by the complete macOS host has not been proved. Recorded-stream tests do not establish those results.

## Licence

Apache License 2.0. See `LICENSE` and `NOTICE`. The [third-party notices](THIRD_PARTY.md) identify the other software in a build.
