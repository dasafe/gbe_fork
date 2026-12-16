# Network diagnostics

Set `steamhttp_diagnostics=1` under `[main::connectivity]` in the game's
`steam_settings/configs.main.ini`. Restart the game and reproduce the problem.
Note the local time of the attempt and inspect the latest `source=session` block
in `<saves>/<AppID>/steamhttp.log`. Disable diagnostics when finished.
This setting does not enable HTTP downloads or change the game's login state.

| Log field | Interpretation |
| --- | --- |
| `session` | Initial client offline setting and network configuration. On Windows experimental builds `lan_filter=1` indicates that the LAN filter transaction succeeded. |
| `lan_filter` | Counts of blocked connects, blocked sends and redirected WinHTTP calls since the previous sample. |
| `role` | Client and game server interfaces are separate. The game server starts offline. |
| `subscribe` | The game registered for an event. Registration alone does not mean the event fired. |
| `steam` | Values returned locally. Boolean results use 0/1. Relay and socket availability use the SDK enum (100 current, 0 unknown). Repeated identical polls within two seconds are counted in the next entry's `prior_repeats`. |
| Ticket methods | A nonzero ticket result means the emulator returned a local handle. A `.queued` event reports the local callback result. Neither establishes that an external service accepted the ticket. |
| `create`, `send`, `network` | SteamHTTP request creation, dispatch and completion. Match by role and request ID. `curl=0` means transport success. Check HTTP status separately. |
| `process_tcp` | Windows samples the process's connecting and established TCP connections to ports 80 and 443 on its background tick. It logs changes and a heartbeat every 15 seconds. Nonzero IPv4 or IPv6 errors indicate unavailable samples. |

TCP samples include background work by the emulator. They do not identify
the request, service or response. Short connections, reused connections,
UDP and other ports can escape detection. A lack of SteamHTTP events does
not establish that the game is offline.

## Correlating a Web API ticket with a failed download

With `trace_version=2` in the session line, group `source=web_ticket` entries by
role and attempt number. The number is local to this run. The trace tracks the
last 64 attempts per role in memory. It never writes ticket handles or contents.

* `queued` indicates that the emulator prepared the response. `has_data=0`
  indicates an empty payload even if the local result was OK.
* `dispatch` and `returned` bracket the application's callback. For manual
  delivery, `manual_queue` means pending and `manual_read` means retrieved.
* `no_listener`, `removed`, `expired` and `cleared` report what happened to a
  pending callback. Multiple listeners can receive the same attempt.
* `cancel` shows how many deliveries started and the milliseconds since the
  first one. Cancellation can happen inside the callback. It is not proof
  of an authentication error.

For five seconds after queuing, the Windows worker logs each TCP sample.
`measured` counts established web connections with available byte counters.
If available, `sent_total` and `received_total` sum the lifetime counters of
those connections. Totals can fall when a connection closes. `measured=0`
means there is no byte evidence. The emulator does not enable OS tracing.
No TCP sample can establish the HTTP status of an encrypted third-party request.

## Epic Online Services on Windows x64

For a single test game, set `steamhttp_diagnostics=1` and
`eos_diagnostics_appid=<numeric AppID>` under `[main::connectivity]`.
Restart and trigger the feature once. Allow ten seconds for the summary.
Set the AppID option back to `0` and restart when done.

This opt-in uses the [EOS SDK logging interface](https://dev.epicgames.com/docs/epic-online-services/eos-fundamentals/logging-interface/logging-guide/enable-eos-logging).
It replaces the process-wide log callback and changes Core, Auth and Connect
log levels for the session. An existing logger may stop receiving messages.
The emulator module stays mapped until process exit so the callback remains
valid. The SDK must already be loaded when the client requests a Web API
ticket. The diagnostic never initializes EOS or alters login responses.

Look for `source=eos` in the same log.

* `stage=register` reports the status of setting up logging. Zero means
  setup succeeded for that field. A value of -1 means the call was skipped.
  `sdk_not_loaded`, `exports_missing` and `owner_unavailable` prevent collection.
* `stage=begin` opens a ten-second window. A subsequent ticket starts a new
  window. `after_ms` is measured at callback time. File timestamps reflect
  the later write by the worker.
* `stage=event` includes only recognized fields such as the HTTP status, numeric
  backend error and a known error suffix. `mentions` and `mentions_steam`
  indicate text matches in an SDK message. The SDK can log background work
  in the same window. No login callback or HTTP response body is captured.
* `stage=end` counts all messages received in the window, including filtered
  ones. `dropped` counts events lost when the 64-entry buffer filled.
  No messages, a cancellation or an HTTP 400 alone cannot establish that a
  particular ticket was rejected. Check for an explicit token validation
  error on the relevant authentication operation.

## Local checks

Run `python tests/steam_http/run.py` with Python 3, OpenSSL, a C++17 compiler
and libcurl development files. The harness uses local HTTP and HTTPS servers,
the real SteamHTTP and callback implementations, and stand-ins for storage and the game.

For the standalone EOS checks, compile `tests/steam_http/eos.cpp` on Win64
with C++17 and the repository's `dll` directory on the include path. Run
the executable in an empty scratch directory. The checks use synthetic
messages and require neither an EOS installation nor network access.
