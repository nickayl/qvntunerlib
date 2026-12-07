# Native interface, version 1

Served by `NativeApiFrontend`; every path starts with `/api/v1`. JSON is UTF-8; a refusal is `{"code":"<stable code>"}`. A request that changes the device carries `Authorization: Bearer <token>`, the value of `QVNTUNER_TOKEN` (16 characters or more); with no token configured such a request is refused.

| Method and path | Answer | Refusals |
|---|---|---|
| `GET /health` | `{"status":"ok","api":1}` | |
| `GET /devices` | `[{"name","detail","systems":[...]}]`, as the machine has them now | |
| `GET /lineup` | `[{"number","name","originalNetwork","transportStream","service"}]` | |
| `GET /guide.xml` | XMLTV; channel ids are the line-up numbers | |
| `GET /scan` | `{"running","asked","total","services","outcome"}`; outcome `none`, `completed`, `interrupted`, `nothing_found` | |
| `POST /scan` | 202 with the status above | 401 `token.invalid`, 403 `scan.disabled`, 409 `scan.already_running` or `tuner.busy` |
| `GET /signal` | `[{"tuner","open":false}]` or `{"tuner","open":true,"locked","strength","noiseRatio"}`; a measure is `{"value","unit"}` with unit `counter`, `percent` or `millidecibel`, or `null` | |
| `GET /signal` with `Accept: text/event-stream` | the same document as one `data:` event a second | |

Channels are streamed by the HDHomeRun frontend (`/auto/v<number>`, `video/mp2t`; 404 unknown channel, 503 with `X-HDHomeRun-Error: 805 All Tuners In Use`).

A change to this table is a change of contract: it moves with `tests/contract/*Cases.json`, which Quven reads too, and a breaking one raises the version.