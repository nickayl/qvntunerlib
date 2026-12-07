# Changelog

All notable changes to qvntuner are documented in this file. Versions follow Semantic Versioning. The native HTTP interface retains its independent API version.

## [0.4.0] - 2026-12-07

### Added
- Durable scan generations, named start refusals, and the cumulative logger failure count.
- Structured device inventory refusals and stream lifecycle diagnostics.

### Changed
- Explicit TSDuck platform and vendor extension ownership instead of singleton accessors.
- Carrier parsing registry and shared ABI status mapping.
- Credential-safe native diagnostics and bounded callback lifetimes.

## [0.3.0] - 2026-12-07

### Added
- Windows SAT>IP client and server through a versioned MSVC C ABI.
- Shared carrier and signal representations, and executable-relative bridge loading.
- Pinned LIVE555 source archive for reproducible builds.

## [0.2.0] - 2026-12-07

### Added
- Optional SAT>IP frontend on Linux for DVB-T, DVB-T2 and DVB-C, with unicast RTP and RTCP.
- Shared multiplex reception and PID selection for RTSP viewers, with recording priority.
- SAT>IP device description and SSDP announcements.
- Product version from `qvntuner --version` and native health; HTTP API version remains 1.

## [0.1.0] - 2026-12-07

### Added
- Local tuner host, HDHomeRun compatibility and the versioned native HTTP interface.
- Configuration and supervised child mode, service management, persistent line-up, recording leases and optional transport-only diagnostics.
- Native backend implementations and recorded-stream test coverage.
