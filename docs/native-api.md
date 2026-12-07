# Native interface, version 1

Served by `NativeApiFrontend`; every path starts with `/api/v1`. JSON is UTF-8; a refusal is `{"code":"<stable code>"}`. A request that changes the device carries `Authorization: Bearer <token>`, the value of `QVNTUNER_TOKEN` (16 characters or more); with no token configured such a request is refused.

| Method and path | Answer | Refusals |
|---|---|---|
| `GET /health` | `{"status":"ok","api":1,"lineup":"<origin>","version":"<SemVer>"}`; origin `empty`, `restored`, or `scanned`; product version is independent of API version; optional `scanRefusal` names the last refused scan start, omitted after an accepted start; optional `logFailures` counts logger errors, omitted at zero | |
| `GET /devices` | `[{"name","detail","systems":[...],"vendorId","productId"}]; IDs are four lowercase hexadecimal digits or null`, as the machine has them now | |
| `GET /lineup` | `[{"number","name","originalNetwork","transportStream","service"}]` | |
| `GET /guide.xml` | XMLTV; channel ids are the line-up numbers | |
| `GET /scan` | `{"running","asked","total","services","outcome","resumedFrom","issues","band","preview","generation"}; resumedFrom is null or a group count; issues are [{"frequency","delivery","plp","code"}]`; outcome `none`, `completed`, `interrupted`, `nothing_found` | |
| `POST /scan` | 202 with the status above | 401 `token.invalid`, 403 `scan.disabled`, 409 `scan.already_running`, `tuner.busy` or `scan.generation_exhausted`; 503 `scan.persistence_refused` or `scan.worker_unavailable` |
| `DELETE /scan` | 204, including no running scan; cancellation requests do not wait for the tuner | 401 `token.invalid`, 403 `scan.disabled` |
| `GET /signal` | `[{"tuner","open":false}]` or `{"tuner","open":true,"locked","strength","noiseRatio","quality"}`; a measure is `{"value","unit"}` with unit `counter`, `percent` or `millidecibel`, or `null`; quality is a percent measure distinct from the noise ratio | |
| `GET /signal` with `Accept: text/event-stream` | the same document as one `data:` event a second | |
| `POST /recordings/leases` with `{"channel":<number>}` | 201 `{"lease":"<id>","channel":<number>,"tuner":<index>}` | 400 `recording.invalid`, 404 `channel.unknown`, 409 `tuner.busy`, 401 `token.invalid`, 403 `recording.disabled`, 503 `tuner.failed` |
| `GET /recordings/leases` | 200 array of lease descriptors | 401 `token.invalid`, 403 `recording.disabled` |
| `DELETE /recordings/leases/<id>` | 204, including absent or already released ids | 401 `token.invalid`, 403 `recording.disabled` |

`generation` is an unsigned 64-bit integer. It is zero before the first accepted start, increments on every accepted start including a resumed or aborted scan, and survives restart when a data directory is configured. A refusal before generation reservation does not advance it.

All recording lease routes require the bearer token. IDs are opaque 128-bit capabilities, hex encoded, never logged, and not cached; a lease that never opens a stream expires after 60 seconds. Opening a recording keeps same-multiplex viewers sharing; a recording takes a viewer or a scan from another multiplex, interrupting the scan before tuning. `GET /auto/v<number>?lease=<id>` streams the claimed channel without a bearer token: 404 `lease.unknown` for an absent or expired id, 409 `lease.channel_mismatch` when the number differs. Release ends the recording stream without ending same-multiplex viewers.

Scan `band` is `[{"frequency":<hertz>,"channels":<count-or-null>}]` in carrier group order. The configured groups are present before the first scan; discovered groups append, at most 64. The length equals `total`. A frequency can repeat when distinct explicit groups request it. `null` is pending, `0` was asked without finding services; while running the first pending group is being asked. `preview` is the first 12 distinct nonempty service names in reception order, bounded to 128 UTF-8 bytes per name. Resume retains the consumed band and preview. A stop accepted before the commit point leaves the line-up and file untouched and reports `interrupted`; a stop arriving after the worker claims the commit has no effect and the scan completes. The checkpoint resumes within 15 minutes. Token checks apply to both POST and DELETE.

HTTP: 2 s read and keep-alive deadlines; 10 s write deadline. Each frontend has 8 to 32 workers and a queue of 64; an SSE connection or streamed channel holds one worker.

Channels are streamed by the HDHomeRun frontend (`/auto/v<number>`, `video/mp2t`; 404 unknown channel, 503 with `X-HDHomeRun-Error: 805 All Tuners In Use`; 503 JSON `tuner.plp_required` or `tuner.plp_unsupported` for a pipe refusal).

A change to this table is a change of contract: it moves with `tests/contract/*Cases.json`, which Quven reads too, and a breaking one raises the version.
