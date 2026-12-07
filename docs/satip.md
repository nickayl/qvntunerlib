# SAT>IP client

| Point | Contract |
|---|---|
| State | Parked for F4; no backend or catalogue registration is built. |
| Wire | SES SAT>IP SETUP returns `com.ses.streamID`; PLAY and TEARDOWN address `/stream=<id>`. |
| Dependency | LIVE555 2026.09.23 ignores `com.ses.streamID` in its private RTSP response parser; its public client API cannot recover the stream ID. |
| Option: upstream hook | Request a protected response-header hook in LIVE555. Retains the library's RTSP, RTP and RTCP implementation; depends on upstream acceptance and LGPL distribution review. |
| Option: own RTSP control | Implement the SAT>IP control session and use a library for RTP/RTCP. Takes on framing, timeouts, session lifetime, status, transport negotiation and security maintenance. |
| Proof required | Scripted SETUP/PLAY/TEARDOWN, refusal and disconnect; a physical SAT>IP server and representative DVB carriers. No hardware proof available. |

Specification: [SAT>IP v1.2.2](https://www.vdr-portal.de/index.php?attachment%2F49142-satip-specification-version-1-2-2-pdf%2F=).
Source archive: [LIVE555 2026.09.23](https://src.rrz.uni-hamburg.de/files/src/live555/live.2026.09.23.tar.gz), SHA-256 `22da8a0e12219f049051052317ff3774eaae888e6f94fd7be746bc236ad0d7eb`.
