# Production uptime

[Production uptime](../.github/workflows/uptime.yml) runs every 15 minutes
from the default branch. It uses the same two repository variables as the
web build. Forks opt in by defining both.

| Target | Default origin | Read-only checks |
| --- | --- | --- |
| `FPS_CLIENT_URL` | `https://fps.yanzhenchen.ca` | Game canvas and script reference at `/`, protocol and release ID at `/version.json`, first eight bytes of `/fps_client.wasm` |
| `FPS_WEB_SERVER_URL` | `wss://fps-server.yanzhenchen.ca` | Public `/status.json` over HTTPS, including the protocol, phase, map and player list shape |

The public client and server must speak the same protocol. The monitor
uses their published versions so a pending change on main cannot cause
a false alarm. The checks never join matches, create profiles, record
player names or touch the release process.

## Alerts and recovery

A failed sample triggers up to two retries a minute apart. Three consecutive
failed samples produce an error annotation and a failed **Production uptime**
run. Enable GitHub Actions notifications for workflow failures to receive
alerts. Look at the run summary for the individual samples and affected
service. A protocol mismatch can occur briefly during a server-first
upgrade. If it persists, inspect the current [deployment](deploy.md).

The next successful scheduled check reports **FPS recovered** in its
annotation and summary when the previous completed check failed. A history
API error leaves the current health check running, with the usual availability
summary. No issue, webhook or external credential is required.

These are sampled availability checks. GitHub can delay scheduled runs.
The checks cover the public web and status endpoints. Browser startup and
real game connections are covered separately in CI.

## Test without touching production

Run `python3 -B tools/test_uptime.py`. Pull requests changing the monitor
run these same fixtures. They simulate a sustained outage and recovery,
a brief timeout, an upgrade in progress and invalid responses. Requests,
sleeps and the Actions summary are all local test doubles.
