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

## Local checks

Run `python tests/steam_http/run.py` with Python 3, OpenSSL, a C++17 compiler
and libcurl development files. The harness uses local HTTP and HTTPS servers,
the real SteamHTTP and callback implementations, and stand-ins for storage and the game.
