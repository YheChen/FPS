# Deployment

Two pieces (see [ADR 0005](decisions/0005-web-client.md)):

- **Client** → static WebAssembly on **Vercel**.
- **Server** → `fps_server` on a **ThinkPad T14 at home** (Fedora), behind
  **Caddy** terminating TLS so the browser can reach it over `wss://`. Both run
  as a Docker Compose stack; a native systemd install is documented as the
  alternative.

```
browser ──https://fps.yanzhenchen.ca──▶ Vercel (static .wasm/.js/.data)
   │
   └──wss://fps-server.yanzhenchen.ca──▶ Caddy (TLS) ──ws://127.0.0.1:7778──▶ fps_server
                                        └────────── Docker Compose ───────────┘
```

**Two hostnames, and mixing them up is the likeliest way to break this:**

| Name | DNS record | Points at | Serves |
|---|---|---|---|
| `fps.yanzhenchen.ca` | `CNAME` → Vercel | Vercel's CDN | the client — this is the link you share |
| `fps-server.yanzhenchen.ca` | `A` → your public IP | the T14 | the game server, `wss://` only |

Consequences worth internalising:

- **Check `/status.json` on the server hostname.** A plain `GET /` returns
  404. A 502 can occur while the game server is starting. If it persists,
  check the server logs and the proxy upstream in §1.
- **Only `fps-server` is dynamic.** The DDNS timer (§4) must maintain that
  record. Point it at `fps` and it will replace the Vercel CNAME with an A
  record for your house, every five minutes.
- **The server hostname is compiled into the client.** `FPS_WEB_SERVER_URL` is
  a build-time define, not runtime config, so renaming the server means
  rebuilding and redeploying the client — see §5.

Why split it at all rather than serve both from the T14: Vercel gives the page
HTTPS and a CDN for free, so the T14 needs exactly **one** inbound port and
never serves a byte of static content. It also fails cleanly — if the T14 is
off, the page still loads and reports a connection error instead of not
loading at all.

Why the proxy: a page served over HTTPS may only open secure (`wss://`)
WebSockets, and a certificate authority needs a domain, not a bare IP. Caddy
owns the certificate and keeps the C++ server as plain `ws://` on localhost.

**Bandwidth.** In a 16-player team deathmatch on arena02, the server
averaged 4,598 bytes of [snapshot payload](packet-format.md) per second
per player with prompt acknowledgements. That amounts to about 0.59 Mbit/s
of upstream snapshot data across one full room. Allow extra capacity for
other events, voice, transport overhead and full snapshots after loss.

---

## 0. Three checks before anything else

Run these on the T14. Each one decides part of the setup below.

```sh
curl -s ifconfig.me; echo          # public IP as the internet sees it
cat /etc/os-release | head -2      # distro and version
dig +short NS yanzhenchen.ca       # who serves DNS
```

**Is the public IP the same as your router's WAN IP?** (Check the router's
status page.)

| Result | What it means | Which path below |
|---|---|---|
| Same | You have a real public IP; port forwarding will work | §3 **A**, **B**, or **D** |
| Different | You are behind **CGNAT** — no port forwarding can ever work | §3 **C** or **D** |

**D (Tailscale Funnel) works either way and needs nothing forwarded**, so if
this check is inconvenient to run, start there and come back to it only if you
want your own domain.

**Distro:** the build needs **CMake ≥ 3.25** and a **C++23** compiler. Current
Fedora ships CMake **4.3** and GCC **16.1** (both verified in CI); Ubuntu 24.04
has CMake 3.28 and GCC 13, and Debian 13 is fine too. Ubuntu 22.04 is **not** —
CMake 3.22 and GCC 11 are both too old, and you would be building toolchains
before the game. Check with `cmake --version && g++ --version`.

CMake 4 is worth a note because it *removed* compatibility with projects
declaring `cmake_minimum_required` below 3.5, which some transitive
dependencies still do. The server build is unaffected. If you ever enable
`FPS_ENABLE_WEBRTC` on this machine, `third_party/CMakeLists.txt` already
scopes a `CMAKE_POLICY_VERSION_MINIMUM` around the one dependency that needs
it.

Commands below are given for **Fedora** (`dnf`, `firewalld`, SELinux) with the
Debian/Ubuntu equivalent alongside. The `deploy-build` CI job builds the server
in both a `fedora` and an `ubuntu:24.04` container, so neither set is guesswork.

**DNS:** `yanzhenchen.ca` answers with `*.ns.porkbun.com`, so the zone lives
at **Porkbun**. That decides two things: the DNS-01 path (§3 B) uses Porkbun's
API module, not Cloudflare's, and dynamic DNS (§4) uses Porkbun's API too.
Porkbun's API has to be enabled per domain in their panel before either works.

Whoever serves your zone, the same rule holds: the DNS-01 module must match
them, and there is no module that works for "whatever provider". Check with
`dig +short NS <domain>` rather than assuming from where you bought it —
registrar and DNS host are often different.

---

## 1. Run the server — Docker (recommended)

The whole stack, server plus TLS proxy, is two files in `deploy/`. This is the
path to prefer: reproducible, survives reboot, and the image carries a health
check that speaks the real game protocol rather than just pinging a port.

```sh
git clone https://github.com/YheChen/FPS.git ~/fps
cd ~/fps
cp deploy/.env.example deploy/.env
$EDITOR deploy/.env                      # FPS_DOMAIN at minimum

sudo systemctl enable --now docker       # so the stack comes back after reboot
docker compose -f deploy/compose.yaml --env-file deploy/.env up -d --build
```

Check it:

```sh
docker compose -f deploy/compose.yaml ps          # server should be "healthy"
docker compose -f deploy/compose.yaml logs -f server
```

The server container is `read_only`, drops all capabilities, sets
`no-new-privileges`, and is capped at 512 MB. Only Caddy publishes ports
to the host. Keep the plain WebSocket port 7778 private.

Deploy [compose.yaml](../deploy/compose.yaml) and
[Caddyfile.docker](../deploy/Caddyfile.docker) together. Compose
[starts Caddy first](https://docs.docker.com/compose/how-tos/startup-order/).
The server joins its network namespace with `network_mode: "service:caddy"`,
so Caddy can proxy to `127.0.0.1:7778`. The server accepts the final IP in
[`X-Forwarded-For`](https://caddyserver.com/docs/caddyfile/directives/reverse_proxy#defaults)
only from a loopback peer. This gives browser players individual addresses
for bans and HTTP rate limits. Caddy's [admin API](https://caddyserver.com/docs/api)
uses a Unix socket inside its own container at `/run/caddy-admin.sock`.

Two Fedora-specific notes. Bind mounts in `compose.yaml` carry `:z` because
SELinux is enforcing; without it the container gets a permission denial whose
message does not mention SELinux. And the certificate lives in a **named
volume**, so `docker compose down` does not throw it away and re-hit Let's
Encrypt rate limits on the next start.

### Server console

On the Docker host, run `docker attach fps-server`. Compose keeps stdin open
and allocates a terminal (`stdin_open: true` and `tty: true`). Type `status`
and press Enter to list rooms, connected players, their IDs and addresses.
Use the ID from that list. The console accepts one command per line and logs
each command. Only operators with access to the server's stdin can use it.

**To detach and leave the game running, press Ctrl-P, then Ctrl-Q.**
Ctrl-C while attached can stop the server. See
[Docker's attach guide](https://docs.docker.com/reference/cli/docker/container/attach/).
For read-only monitoring, use `docker logs -f fps-server`.

| Command | Effect |
|---|---|
| `suspects` | Print aim review evidence from this and the previous match in each room. No player action is taken. |
| `kick <id>` | Disconnect the player. They can reconnect immediately. |
| `ban <id> [minutes]` | Disconnect the player and block their IP and profile server-wide. Omit the duration for a permanent ban. |
| `banprofile <id> [minutes]` | Ban only a connected player's profile. Omit minutes for a permanent ban. |
| `unban <address or profile hash>` | Remove an address and its linked profiles, or lift just the profile restriction. |
| `admin add <id>`, `admin remove <id>` | Grant or revoke in-game administration for a connected profile. |
| `reports` | Print the open reports, including recent chat and available replay references. |
| `mute <id>` | Toggle the player's chat and voice for everyone in the room. |
| `say <text>` | Send an announcement to every room. |
| `map <map> [mode]` | Switch the first public room to a configured map and optional mode. |
| `bots <n>` | Set the bot count in the first public room. |
| `drain` | Warn players, refuse new games, finish active matches and exit. |

`SIGTERM` and `SIGINT` also start a drain. Empty rooms, warmups and
between-match rooms close immediately. A series finishes only its current
map. The server waits up to ten minutes, then saves and exits. A second
signal skips the wait. Quick Play clients retry automatically. Private
rooms close, so their hosts need to create new rooms after the update.

Compose allows 11 minutes for a stop, including a minute for final writes.
For a standalone container, use `docker stop --timeout 660 fps-server`.
The native `fps-server.service` uses the same 660-second stop timeout.

The server saves up to 100 flagged matches under
`<replay-dir>/reviews/<id>/`. Keep this directory private. It may include
private matches, player names and editor layouts. It is outside the HTTP
replay index. The log prints the directory name when writing succeeds.
Look up the flagged tick ranges in `evidence.txt`. Use
`fps_server --replay <path>/match.replay` to verify the recording, leaving
`map.json` beside it for a custom layout. For a built-in arena, open the
same recording in `fps_client --replay` with a matching build. Subtract the
recording's start tick from a reported tick and divide by 60 for seconds.
Review the whole exchange before deciding whether to act. Latency, short
sightlines and a player's control setup can affect the measurements.

Keep the `maps/` directory beside the stats file private. Each `.fpsmap`
contains the validated editor JSON, the publisher's profile hash, voter
hashes, play count and featured flag. The server checks the filename against
the JSON digest and revalidates the map on restart. Back up the directory
along with the profiles. Players receive only public metadata and JSON over
the game connection. Use the in-game map library to remove a publication.

Keep `fps_admins.txt` and `fps_reports.txt` private beside the bans file.
The admin list holds up to 256 profile hashes. Changes from the console
take effect immediately. Every in-game action requires a current admin
profile. The server logs actions and limits list requests to ten per
second and mutations to one per second. Only the local console grants
roles. Treat admin recovery codes as credentials. ENet is unencrypted,
so use WSS on desktop or in the browser for remote administration.

The newest 128 open reports keep the room, time, map, reason, available
profile hashes and up to 360 bytes of recent filtered chat. When a public
match is archived, the server replaces its pending reference with the
archive filename. Replay retention still applies. Private and warmup
games have no public recording. Resolving a report removes its evidence
from the queue. Neither file is served by the HTTP endpoints.

The server adds profile hashes to the address entry for each address ban. A
profile remains blocked if its owner changes networks. The ban file
also accepts older address-only rows. Back up the stats volume before
upgrading. After the first save, stats use version 9 and older servers
cannot load the file. All public boards filter both profiles and legacy
rows before choosing the top ten. Restart after editing `assets/moderation.txt`
to apply the word list to saved names too. The server still excludes default
names, guest labels and built-in slurs when the file is missing.

Address bans include everyone sharing the same public IP. Check `status`
before banning, especially with a tunnel or another proxy in front of Caddy.
The Docker health check connects from `127.0.0.1`. Banning that address
would also block the probe. The `fps-stats` volume keeps
`/var/lib/fps/fps_bans.txt` beside `stats.bin` across restarts. Protect
access to that file and the console logs, which can contain player IPs.

Continue to §3 for TLS once the server passes its health check.

<details>
<summary><b>Alternative: build and run natively (no Docker)</b></summary>

Everything from here to §3 is the non-Docker path. It is fine, and it is what
the `deploy-build` CI job exercises, but you have Docker and the compose stack
is less to get wrong.

### Build

```sh
# Fedora
sudo dnf install -y git cmake ninja-build gcc-c++ make ca-certificates

# Debian / Ubuntu
sudo apt update && sudo apt install -y git cmake ninja-build build-essential ca-certificates
```

```sh
sudo git clone https://github.com/YheChen/FPS.git /opt/fps
cd /opt/fps
cmake --preset release -DFPS_BUILD_CLIENT=OFF -DFPS_BUILD_TESTS=OFF
cmake --build --preset release --target fps_server --parallel
```

**`FPS_BUILD_CLIENT=OFF` is not optional on a headless host.** Without it the
*configure* step fails — not the build. SDL3's CMake hard-errors with "could
not find X11 or Wayland development libraries" whether or not anything links
it, so simply not building `fps_client` is not enough. The flag skips SDL3,
ImGui, glad and miniaudio entirely: they are never fetched, so the server build
is also markedly faster and needs no graphics packages at all.

(This guide previously said no graphics packages were needed and gave a command
without the flag. That command could not have worked. The `deploy-build` CI job
exists now so the claim is checked rather than asserted: bare `fedora` and
`ubuntu:24.04` containers, exactly the install lines above, `fps_server` only,
then start it — and it asserts SDL/ImGui/miniaudio were never fetched.)

Sanity check it before wiring anything up:

```sh
./build/release/game/fps_server --ws-port 7778 --no-enet --bots 2 --run-seconds 10
```

You should see the map load, a tick rate near 60/s, and two bots in the player
count.

### Run it as a systemd service

```sh
sudo useradd --system --home /opt/fps --shell /usr/sbin/nologin fps
sudo chown -R fps:fps /opt/fps
sudo cp deploy/fps-server.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now fps-server
systemctl status fps-server      # active, listening on ws 7778
```

The unit runs `--ws-port 7778` for browser players and keeps ENet on UDP 7777
for native ones. **For a home server, prefer browser-only**: add `--no-enet`
to `ExecStart` and you have one fewer port to forward and one fewer listener
exposed.

Run `fps_server` in a terminal to use the console on a native install.
The supplied systemd unit has no interactive stdin and keeps `/opt/fps`
read-only. To persist vote-kick bans under systemd, add
[`StateDirectory=fps`](https://man7.org/linux/man-pages/man5/systemd.exec.5.html)
under `[Service]` and append `--stats /var/lib/fps/stats.bin` to `ExecStart`.
This gives the service a writable directory for stats and `fps_bans.txt`.

</details>

### Optional: accept WebRTC clients

Browsers reach the server over WebSockets, which is TCP and head-of-line
blocks. `--webrtc` also accepts DataChannel clients, which gives browsers real
UDP semantics (docs/networking.md). It needs `--ws-port`, because signalling
rides that connection:

```bash
./build/release/game/fps_server --ws-port 7778 --no-enet --webrtc --bots 2
```

**The deployed stack does not run this.** `deploy/Dockerfile` builds with
`FPS_ENABLE_WEBRTC=OFF`, so the image has no `--webrtc` at all and browsers on
the live site connect over `wss://`. Turning it on means fetching
libdatachannel (five submodules and a TLS backend) into the image and opening
a UDP port range on the router — a deployment change, not a flag. Until then
`rtc://` works against a locally built server, which is what it was verified
against.

## 2. Keep the laptop awake

This applies either way, Docker or not. A closed lid suspends the machine on a
desktop install — Fedora Workstation included — and that takes the server with
it:

```sh
sudo tee /etc/systemd/logind.conf.d/99-fps.conf <<'EOF'
[Login]
HandleLidSwitch=ignore
HandleLidSwitchExternalPower=ignore
EOF
sudo systemctl restart systemd-logind
sudo systemctl mask sleep.target suspend.target hibernate.target hybrid-sleep.target
```

Fedora Workstation also has GNOME's own idle-suspend, which is separate from
logind and will still put the machine to sleep:

```sh
gsettings set org.gnome.settings-daemon.plugins.power sleep-inactive-ac-type 'nothing'
```

Leave it plugged in. Charge thresholds are worth having so a permanently
plugged-in battery is not held at 100% — check what is currently set:

```sh
cat /sys/class/power_supply/BAT0/charge_control_{start,end}_threshold
```

20/80 is a good pair for a machine that mostly lives on AC.

---

## 3. TLS — pick one path

On the Docker path, Caddy is already running in the compose stack; A and B are
about how it gets a certificate, and the changes go in
`deploy/Caddyfile.docker` and `deploy/.env`. On the native path, install Caddy
as shown. **D needs neither** — it replaces Caddy entirely.

| Path | Needs inbound | Works behind CGNAT | Your own domain |
|---|---|---|---|
| **A** HTTP-01 | 80 + 443 | no | yes |
| **B** DNS-01 via Porkbun | 443 | no | yes |
| **C** Cloudflare Tunnel | nothing | **yes** | yes |
| **D** Tailscale Funnel | nothing | **yes** | no — a `ts.net` name |

**Start with D if you just want it working.** Tailscale is already installed
on this machine, the certificate is automatic, nothing is forwarded, and it
does not care whether you are behind CGNAT. The cost is the hostname: players
get `https://<machine>.<tailnet>.ts.net` rather than `fps-server.yanzhenchen.ca`. For
a deathmatch you share a link to, that is usually a fine trade — and moving to
A/B/C later is a config change, not a rebuild, as long as you rebuild the web
client with the new `FPS_WEB_SERVER_URL`.

### A. HTTP-01 (public IP, port 80 reachable)

The simple case — stock Caddy from the distro:

```sh
# Fedora: caddy is in the official repositories
sudo dnf install -y caddy

# Debian / Ubuntu: Caddy's own repo
sudo apt install -y debian-keyring debian-archive-keyring apt-transport-https curl
curl -1sLf 'https://dl.cloudsmith.io/public/caddy/stable/gpg.key' \
  | sudo gpg --dearmor -o /usr/share/keyrings/caddy-stable-archive-keyring.gpg
curl -1sLf 'https://dl.cloudsmith.io/public/caddy/stable/debian.deb.txt' \
  | sudo tee /etc/apt/sources.list.d/caddy-stable.list
sudo apt update && sudo apt install -y caddy
```

```sh
sudo cp /opt/fps/deploy/Caddyfile /etc/caddy/Caddyfile   # edit the domain first
sudo systemctl enable --now caddy
sudo systemctl reload caddy
```

Forward **TCP 80 and 443** on the router to the T14 (§4).

Many residential ISPs block inbound 80. If Caddy's log shows the ACME
challenge timing out, that is what happened — switch to **B**.

### B. DNS-01 via Porkbun (port 80 blocked, or you just prefer it)

Caddy proves domain control by writing a DNS record instead of answering on
port 80, so **only 443 ever needs to be open**.

The provider has to match wherever the zone actually lives. `yanzhenchen.ca`
is on **Porkbun** (`dig +short NS yanzhenchen.ca` → `*.ns.porkbun.com`), so
that is the module to build. Stock Caddy has no DNS modules compiled in at
all:

```sh
sudo dnf install -y golang          # Debian/Ubuntu: sudo apt install -y golang-go
go install github.com/caddyserver/xcaddy/cmd/xcaddy@latest
~/go/bin/xcaddy build --with github.com/caddy-dns/porkbun
sudo install -m 0755 ./caddy /usr/bin/caddy      # replaces the packaged binary
sudo restorecon -v /usr/bin/caddy                # Fedora: relabel for SELinux
caddy list-modules | grep dns.providers.porkbun
```

Take a recent version of the module: Porkbun moved their API hostname, and
builds before `v0.20` stopped working when the old endpoint was retired.

The `restorecon` matters on Fedora: overwriting a packaged binary can leave it
with the wrong SELinux label, and the failure mode is a permission denial that
looks nothing like a labelling problem.

Porkbun issues a **pair** of credentials, not a single token — and API access
must be switched on **per domain** in their panel (Domain Management →
Details → API Access). Miss that toggle and the keys are valid while the zone
still refuses updates, which reads exactly like a wrong key. Get them from
Account → API Access, then keep them out of the Caddyfile:

```sh
sudo mkdir -p /etc/systemd/system/caddy.service.d
sudo tee /etc/systemd/system/caddy.service.d/10-porkbun.conf <<'EOF'
[Service]
Environment=PORKBUN_API_KEY=pk1_...
Environment=PORKBUN_API_SECRET_KEY=sk1_...
EOF
sudo chmod 600 /etc/systemd/system/caddy.service.d/10-porkbun.conf
sudo systemctl daemon-reload
```

Then use the DNS-01 stanza in [`deploy/Caddyfile`](../deploy/Caddyfile) —
uncomment the `tls` block — and `sudo systemctl restart caddy`.

(On the Docker path the same block lives in
[`deploy/Caddyfile.docker`](../deploy/Caddyfile.docker), the credentials go in
`deploy/.env`, and the `caddy:2-alpine` image needs rebuilding with the module
— the Caddyfile comment has the three-line Dockerfile for it.)

Forward **TCP 443** only.

### C. Cloudflare Tunnel (behind CGNAT)

If your public IP differs from the router's WAN IP, no inbound port can reach
you. A tunnel dials *out* from the T14 and Cloudflare accepts connections on
its edge, so **nothing needs forwarding and Caddy is not needed at all** —
Cloudflare terminates TLS.

**This one has a prerequisite the others do not.** Cloudflare will only route
a hostname in a zone it serves, and `yanzhenchen.ca` is on Porkbun — so you
would first have to move the nameservers to Cloudflare (free, but it is a
change to your whole domain, not just this subdomain, and it takes time to
propagate). If you are behind CGNAT and do not want to move DNS, **path D is
the same idea without that cost**.

```sh
# cloudflared: Cloudflare publishes an RPM repo for Fedora and a deb repo for
# Debian/Ubuntu -- see their docs for the current signing key.
sudo dnf install -y cloudflared
cloudflared tunnel login
cloudflared tunnel create fps
cloudflared tunnel route dns fps fps-server.yanzhenchen.ca
```

Point the tunnel at the plain WebSocket server:

```yaml
# /etc/cloudflared/config.yml
tunnel: fps
credentials-file: /root/.cloudflared/<tunnel-id>.json
ingress:
  - hostname: fps-server.yanzhenchen.ca
    service: ws://localhost:7778
  - service: http_status:404
```

```sh
sudo cloudflared service install
sudo systemctl enable --now cloudflared
```

Cloudflare proxies WebSockets on the free plan. Note it adds a hop through
their edge, so expect a little more latency than a direct connection — and
that free-plan tunnels are not a supported path for high-volume game traffic,
though 0.45 Mbit/s is nowhere near any threshold that matters.

### D. Tailscale Funnel (nothing inbound, no Caddy, no domain)

Tailscale is already on this machine. Funnel publishes one local port to the
public internet over Tailscale's edge, with a certificate it manages, on a
`ts.net` hostname. Nothing is forwarded and CGNAT is irrelevant.

Funnel has to be allowed in the tailnet policy first (admin console → Access
Controls → `nodeAttrs` with `funnel`, and HTTPS certificates enabled). Then, on
the T14:

```sh
tailscale serve --bg --https=443 http://127.0.0.1:7778   # only if the port is on the host
tailscale funnel --bg 443
tailscale funnel status                                   # prints the public URL
```

The command above assumes the game runs on the host. In **Compose**, the
`caddy` service owns the network namespace and publishes the ports. To
use a host-side tunnel directly, add `"127.0.0.1:7778:7778"` to `caddy.ports`
and keep port 7778 off the LAN. Check player addresses with `status` before
using bans. A forwarded connection that reaches the container via a bridge
address will share that address with other tunnel users.

Then verify before you trust it, because Funnel is an HTTPS proxy and the
question that matters is whether it carries the WebSocket upgrade:

```sh
python3 tools/ws_smoke.py <machine>.<tailnet>.ts.net 443
```

A `ServerWelcome` back means the whole chain works. Build the web client with
that hostname as `FPS_WEB_SERVER_URL` (§5) and you are done — no §4 at all.

---

## 4. Router, firewall, and dynamic DNS

**Port forward** (paths A and B only) on the router to the T14's LAN address — give it a DHCP
reservation first, or the forward breaks the next time it renews:

| Port | Needed for |
|---|---|
| TCP 443 | `wss://` (all paths except C) |
| TCP 80 | ACME HTTP-01 only (path A) |
| UDP 7777 | native ENet players only — skip it if you run `--no-enet` |

**Host firewall.** Fedora runs `firewalld` and blocks inbound by default, so
this step is not optional there:

```sh
# Fedora
sudo firewall-cmd --permanent --add-service=https
sudo firewall-cmd --permanent --add-service=http     # path A only
sudo firewall-cmd --permanent --add-port=7777/udp    # native players only
sudo firewall-cmd --reload
sudo firewall-cmd --list-all                         # confirm

# Debian / Ubuntu, if ufw is active
sudo ufw allow 443/tcp
sudo ufw allow 80/tcp      # path A only
sudo ufw allow 7777/udp    # native players only
```

**DNS.** Paths C and D need none of this — the tunnel keeps its own routing.
For A and B, set the record up at Porkbun as follows.

*Credentials* (Account → [API Access](https://porkbun.com/account/api)). Porkbun
issues a **pair**: an API key `pk1_…` and a secret `sk1_…`, and the secret is
shown exactly once.

Then the step that is easy to miss and hard to diagnose: **API access is
per-domain and off by default.** Domain Management → `yanzhenchen.ca` →
Details → toggle **API ACCESS** on. Without it the keys are perfectly valid and
every write to this zone is refused, which presents as a wrong-key error.

Check both at once — this endpoint also reports your public IP, so it doubles
as the value the `A` record needs:

```sh
curl -sX POST https://api.porkbun.com/api/json/v3/ping \
  -H 'Content-Type: application/json' \
  -d '{"apikey":"pk1_...","secretapikey":"sk1_..."}'
```

`{"status":"SUCCESS","yourIp":"..."}` means keys and toggle are both good. Run
it **from the server**, or `yourIp` is whatever network you happened to be on.

*The record.* Domain Management → `yanzhenchen.ca` → DNS → add:

| Type | Host | Answer | TTL |
|---|---|---|---|
| `A` | `fps` | the `yourIp` from above | `600` |

Host `fps` produces `fps-server.yanzhenchen.ca`. TTL 600 rather than the default,
because a residential IP rotates and a stale record should expire quickly.
Confirm with `dig +short fps-server.yanzhenchen.ca`.

*Keeping it current.* Residential IPs change, and faster than you would
guess — ours moved twice in one evening, once between writing the address down
and creating the record. Automate it from the start rather than after the
second confusing outage:

```sh
sudo install -d -m 0755 /etc/fps
sudo install -m 0600 /dev/null /etc/fps/porkbun.env
```

Put the credentials and target in `/etc/fps/porkbun.env`:

```sh
PORKBUN_API_KEY=pk1_...
PORKBUN_API_SECRET_KEY=sk1_...
PORKBUN_DOMAIN=yanzhenchen.ca
PORKBUN_SUBDOMAIN=fps-server
PORKBUN_TTL=600
```

Check it before scheduling anything — `--dry-run` reads but never writes:

```sh
python3 tools/porkbun_ddns.py --env-file /etc/fps/porkbun.env --dry-run
```

Then install the timer (edit `ExecStart` in the unit if the repo is not at
`/opt/fps`):

```sh
sudo cp deploy/porkbun-ddns.* /etc/systemd/system/
sudo systemctl enable --now porkbun-ddns.timer
```

```sh
systemctl list-timers porkbun-ddns.timer && journalctl -u porkbun-ddns -n 20
```

It runs every five minutes, learns the address from Porkbun's own `/ping`
endpoint, and **only writes when the record actually differs** — so a stable
IP costs one read per run and changes nothing.

Keep the pair in `deploy/.env` (gitignored) or the systemd drop-in from §3 B —
never in the Caddyfile, which is world-readable in `/etc/caddy`.

**Verify:**

```sh
curl -I https://fps-server.yanzhenchen.ca     # valid cert, a Caddy or Cloudflare response
```

### If something is denied for no visible reason (Fedora)

SELinux is enforcing by default, and its denials rarely name themselves — a
service simply fails to bind, read, or connect. Before assuming a config error:

```sh
sudo ausearch -m AVC -ts recent          # anything denied in the last few minutes
```

Nothing here should need a policy change: the service runs from `/opt` as an
ordinary unconfined systemd unit, and Caddy from `dnf` ships with policy for
binding 80/443. The two things that do bite are a custom `caddy` binary with
the wrong label (`restorecon`, above) and a non-standard port — if you move the
game server off 7778, `semanage port -a` may be needed before Caddy can proxy
to it. **Do not `setenforce 0` to make a problem go away** on a host you are
deliberately exposing to the internet; read the denial instead.

---

## 5. Client on Vercel

**CI deploys this.** Every push to `main` builds the WASM client, loads it in a
real headless browser, and only then publishes it — so a client that fails to
render cannot reach players, and the deployed binary is the *same artifact*
the smoke test loaded rather than a second compile of the same source.

That closes a footgun this section used to warn about at length: the server
address is compiled in, so a hand-rebuild that forgot `FPS_WEB_SERVER_URL`
silently shipped a client pointing at `ws://localhost:7778`. CI now takes it
from a repository variable and bakes it into every build in the workflow,
including the one under test.

### One-time setup

The project has to exist before CI can push to it, so the first deploy is
manual (see the fallback below), or create an empty project in the dashboard.
Then link it locally once to learn its ids:

```bash
npx vercel@58.9.0 link
```

That writes `.vercel/project.json` containing `orgId` and `projectId`.
**`.vercel/` is gitignored and must stay that way.** Create a token at Vercel →
Account Settings → Tokens, then:

```bash
gh secret set VERCEL_TOKEN
```

```bash
gh secret set VERCEL_ORG_ID --body "$(python3 -c 'import json;print(json.load(open(".vercel/project.json"))["orgId"])')"
```

```bash
gh secret set VERCEL_PROJECT_ID --body "$(python3 -c 'import json;print(json.load(open(".vercel/project.json"))["projectId"])')"
```

Until all three exist the deploy step **skips with a notice rather than
failing** — a fork should not have a red build because it has no Vercel
account. Verify with `gh run view --job deploy-web` after the next push.

Both hostnames default to this deployment's and are overridable per-repository
without touching the workflow:

| Variable | Default | What it is |
|---|---|---|
| `FPS_WEB_SERVER_URL` | `wss://fps-server.yanzhenchen.ca` | compiled into the client's menu default |
| `FPS_CLIENT_URL` | `https://fps.yanzhenchen.ca` | where the deploy is verified afterwards |

Set with `gh variable set FPS_WEB_SERVER_URL --body wss://…`.

### The deploy verifies itself

A deploy that exits 0 and serves the *previous* build is a failure this
project has already had: `vercel.json` once marked these filenames
`immutable`, so returning players kept a client compiled against a hostname
that no longer existed — while every command involved reported success. The
job therefore fetches `$FPS_CLIENT_URL/fps_client.wasm` afterwards and
compares its sha256 against the file it just uploaded, retrying for five
minutes to allow for CDN propagation and failing the build if they never
match. The job compares the live `build.json` digest too, so a change
to the offline package or update script counts even with unchanged wasm.
It also checks that `/` still serves the client page, since the rewrite
can break while the asset is perfectly correct. The version file must match
the artifact byte for byte, and the WASM response must allow revalidation.
Only then can this job update `client-live` with a lease on its previous SHA.

### Manual fallback

Still works, and is what you need for the very first deploy:

```bash
FPS_WEB_SERVER_URL=wss://fps-server.yanzhenchen.ca scripts/build_web.sh
```

```bash
npx vercel@58.9.0 deploy build/web/game --prod
```

`scripts/build_web.sh` stages `vercel.json` beside the artifacts; CMake copies
the web manifest, icons, worker, client scripts and arena packages into
the same directory and writes `build.json`. Rebuild after asset changes.

Vercel serves `.wasm` as `application/wasm` automatically, and `vercel.json`
maps `/` to the client.

**Do not connect the git repository to the Vercel project.** This is not a
contradiction of the CI deploy above — the two are different mechanisms.
Vercel's own Git integration would try to *build* on every push and fail: it
has no Emscripten toolchain, the client takes minutes of C++ to compile, and
`build/` is gitignored so the artifacts are not in the repo at all. CI uploads
an already-built output. Vercel stays pure static hosting either way.

*Custom domain.* Vercel dashboard → Project → Settings → Domains → add
`fps.yanzhenchen.ca`, then create the `CNAME` it asks for at Porkbun. If that
name currently has an `A` record pointing at your house, **delete it first** —
DNS does not permit a name to hold both a CNAME and an A record.

### Offline cache and updates

Keep HTTP revalidation for files whose names stay fixed across deploys.
On HTTPS or localhost, the service worker serves a complete cached release
immediately. After the first frame, on reconnect and once a minute while
visible, the client checks `build.json`. New versions reuse unchanged
files. A build becomes current only after every core file and the default
arena pass integrity checks. Each running tab keeps its own version.
Status, replays, leaderboard requests and the server protocol endpoint
stay outside the cache.

The update button reloads into the staged release. The protocol mismatch
button explicitly requests fresh files before reloading. A failed update
leaves the last complete build available. These checks run in the browser.
The deploy job still checks the CDN directly and the protocol hold applies
as before.

## 5b. Keeping the server current, automatically

CI publishes the client on every push to `main`. Nothing published the
**server** — and on 2026-08-09 the live host was found five milestones behind,
including a merged fix for a denial of service it was still vulnerable to.
Nobody decided that. It is what happens when shipping depends on remembering.

`tools/server_autodeploy.sh` closes it. A timer on the T14 checks whether
`main` moved. Once the protocol guard permits the update, Compose runs
the following steps in order.

1. `build server` prepares the new image while the current game continues.
   A failed build leaves the running server alone.
2. `stop server` sends SIGTERM and waits for the drain. Caddy stays up.
   A failed stop prevents the replacement from starting.
3. `up -d --no-build --wait` brings up the stack and waits for health.
   A failed start repeats the sequence with the rollback commit.

The timer's oneshot unit allows 52 minutes in `TimeoutStartSec`. This
retains the 30-minute build budget and allows an 11-minute stop for both
the update and a possible rollback. Only a server already running the
drain handler can finish matches this way, so schedule the first upgrade
between games. On existing installations, reinstall the script and unit
files below and reload systemd to pick up the new sequence and timeouts.

The script has to be installed to `/opt`, **not** run from the clone. On an
SELinux host — which Fedora is, enforcing — a file under `/home` carries
`user_home_t`, and systemd is not permitted to execute that. Pointing
`ExecStart` into the repo fails with `203/EXEC` and a bare "Permission
denied" that names no cause and looks like a file mode:

```bash
sudo install -D -m 0755 tools/server_autodeploy.sh /opt/fps/tools/server_autodeploy.sh
```

```bash
sudo cp deploy/fps-autodeploy.* /etc/systemd/system/
sudo systemctl daemon-reload
```

```bash
sudo systemctl enable --now fps-autodeploy.timer
```

```bash
systemctl list-timers fps-autodeploy.timer && journalctl -u fps-autodeploy -n 30
```

Run it by hand first — it says exactly what it would do and changes nothing:

```bash
~/GitHub/FPS/tools/server_autodeploy.sh --dry-run
```

### What is deployed is tracked, not inferred

The first version asked *"does `HEAD` equal `origin/main`?"* and treated yes as
"nothing to do". That is a different question. `HEAD` is where the **checkout**
points; it says nothing about what is **running**. On 2026-08-09 that gap took
the live game down twice in one afternoon:

1. A `git pull` by hand moved `HEAD` to `main` without building anything.
   Every run afterwards saw `HEAD == origin/main` and did nothing, while the
   container kept serving the old build — silently, indefinitely.
2. A `docker compose down` left the stack stopped. `HEAD` still equalled
   `origin/main`, so the script still did nothing, and the thing whose job is
   keeping the server up watched it stay down.

So the two questions are now asked separately, against evidence:

| Question | Answered by |
|---|---|
| What is deployed? | `~/.local/state/fps/deployed-commit`, written **only** after a deploy came up healthy. |
| Is it serving? | `docker compose ps` + `docker inspect` on **both** `server` and `caddy`, every run. |

An unhealthy or missing container is redeployed **regardless of any SHA** — a
running server behind a stopped proxy is unreachable from the internet, which
is the only place players are.

`tests/deploy/autodeploy_test.sh` covers the decision table in sixteen cases,
with `docker` stubbed and a temp repository standing in for GitHub. Cases 3
and 4 are the two outages above, and they fail against the old script. It runs
in CI, in about a second.

Two state files, both under `${XDG_STATE_HOME:-~/.local/state}/fps`
(override with `FPS_STATE_DIR`) — outside the clone, so they cannot trip the
dirty-worktree refusal:

- **`deployed-commit`** — the last commit proven to serve. Also the rollback
  target when a deploy fails, which is *not* the same as `HEAD`: after a
  manual `git pull`, `HEAD` is the build that was never proven and the stamp
  is the one that was.
- **`recovery-attempts`** — `<count> <unix-time>`. After five consecutive
  failed recoveries the script backs off to one an hour and says so (exit 2),
  so a server that crashes on startup does not get rebuilt every ten minutes
  forever with the real error buried under identical journal entries. Delete
  the file to retry immediately.

**The first run after installing this rebuilds once**, on purpose: there is no
stamp yet, so nothing knows what is running, and guessing is the bug being
fixed. If you would rather not rebuild at that moment — and you are confident
the container matches the checkout — write the stamp yourself:

```bash
mkdir -p ~/.local/state/fps && git -C ~/GitHub/FPS rev-parse HEAD > ~/.local/state/fps/deployed-commit
```

### Pull, not push

The obvious design is CI reaching in over SSH. That would mean storing a
Tailscale auth key *and* an SSH key to a machine inside your LAN with a third
party, and SSH is not exposed to the internet anyway (only 80/443 are
forwarded). Polling outward hands out nothing and opens nothing. The timer
fetches every ten minutes. The protocol worker checks remote
references once per minute and queries Actions when main is ahead of both
the deployment stamp and the live client.

The unit runs as the account that owns the clone, which is in the `docker`
group — **no sudo anywhere** in the deploy path.

### The protocol guard, which is the point

Client and server ship together; there is no in-protocol compatibility. A
server whose `kProtocolVersion` has moved past the **published** client turns
every connection into `ServerReject(VersionMismatch)` — the game down, from a
green build. So the script:

| Situation | What happens |
|---|---|
| Protocol unchanged | Deploy. This is almost every commit. |
| Protocol changed, published client speaks the new version | Deploy. |
| Protocol changed, published client speaks something else | **Refuse**, exit 2. |
| Protocol changed, no client published at all | **Refuse**, exit 2. |
| No deploy stamp *and* no client published at all | Deploy — a host being set up, with nothing live to break. |
| Redeploying the same commit to recover | Deploy. The protocol cannot move, so the guard does not apply. |

It learns what the published client speaks from the **`client-live` git tag**,
which `deploy-web` moves after it has verified the deploy. That was originally
read from `https://<client>/version.json` over HTTP, and it refused four runs
in a row saying the file could not be read. A tag rides the `git fetch` the
script already does, needs no credential, and nothing can interpose on it.
The separate protocol worker cross-checks `version.json` against this tag
before preparing a switch and again during recovery.

That last table row matters more than it looks. Refusing during a *recovery*
would mean that if the stack went down while the client happened to be
lagging, the guard would keep the server switched off — turning a protection
against outages into one.

The automatic release path never uses `--force`.

The unit sets `SuccessExitStatus=2` so a refusal does not leave it `failed`.
Refusing is the *expected* answer for as long as the client lags, and a unit
permanently red is a unit nobody reads.

Other refusals, both deliberate:

- **A dirty worktree.** Someone was working there by hand; rebuilding would
  either ship their edit or destroy it, and neither is the script's call.
- **A failed health check** rolls back to the previous commit and rebuilds.
  `compose up --wait` blocks on the container's own healthcheck, which is
  `ws_smoke.py` speaking the real protocol to itself.

### A protocol bump releases itself, server first

A push to `main` must pass all ten build, test, image and formatting jobs.
The single `deploy-web` job stages that run’s smoke-tested artifact with
`vercel deploy --prod --skip-domain`. The public domain stays on the old
deployment. CI verifies both deployment IDs, project ownership and readiness.
It compares the project's production target with the public domain both
before and after staging. A mismatch stops the job before the server drains.

`tools/publish_gate.sh` checks the exact main commit, artifact version and
`client-live`. It probes the game through the public TLS WebSocket with
`tools/ws_smoke.py`. An explicit rejection stops a routine publish. A network
failure can only be tolerated for an unchanged, already published protocol.
A first publication needs a successful handshake. For a bump, the server
must accept either the previous protocol or the new one.

1. **Authorize the switch.** The T14 looks for the running step
   `Wait for the protocol upgrade` on that main push. All ten successful
   jobs, plan and stage must belong to the same run and attempt. The host has
   ten minutes from the start of the wait to build and revalidate permission.
   PRs, stale commits, ambiguous API responses and failed uploads cannot
   authorize a switch. Keep the step and job names in `tools/release_request.py`
   synchronized with CI.
2. **Prepare while players are still connected.** The worker checks that
   the timer is idle, the checkout is clean at the recorded commit, the image
   is healthy and the public version agrees with the tag and server protocol.
   It builds a Git archive of the exact candidate into a separate image.
   The old image is retained as `fps-server:previous`. The worker copies the
   existing stats file, when present, to `~/.local/state/fps/stats-before-protocol.bin`.
3. **Drain only the game server.** The worker rechecks authorization,
   records the attempt and image IDs, then stops just the server. An M118
   server has up to eleven minutes to finish matches and save. The first
   update from an older server can interrupt matches. After the stop, the
   same attempt must still be waiting on the same commit. The worker starts
   the new image with the candidate's Compose file and waits for health.
   The checkout, deployment record and `client-live` stay unchanged.
4. **Publish and confirm.** CI allows up to 26 minutes for the build,
   drain, restart and two successful WebSocket probes 20 seconds apart.
   It checks main, the tag and the handshake again before promotion.
   `tools/release_site.sh` sends one project-scoped promotion request to
   Vercel and waits for both the project target and public domain to point
   at the staged deployment. Only read requests retry on transient errors.
   CI verifies the public files before updating `client-live`. The worker
   then records the healthy commit and fast-forwards the checkout. The
   ordinary timer can also finish once publication is confirmed.

### Install the protocol worker once on the T14

Run as the deployment user who owns `~/GitHub/FPS`, can use Docker and has
`gh` authenticated for Actions read access. This worker targets the T14’s
production repository and hostname. It needs a running `crond`, Git, curl,
Python 3.10+ and the existing timer. From the reviewed checkout run

```bash
python3 -EsB tools/protocol_release.py --check
tools/install_protocol_release.sh
journalctl -t fps-rollout -n 30
```

The first command only inspects the host. The installer preserves other cron
entries and installs private copies under `~/.local/share/fps-rollout`.
The worker uses a nonblocking lock. It checks the two installed Python files
against the proposed main commit, so an advance installation stays dormant
until the matching change lands. Reinstall when those files change.
Run `tools/install_protocol_release.sh --uninstall` to remove the schedule
once there is no pending switch. No host credentials are stored in Actions.

### Recovery

- A failed health check restores the previous image when the old public
  site and tag still match. If verification fails after a domain switch,
  the separate Vercel rollback request requires the project target and
  domain to still point to this attempt and the live tag to be unchanged.
  On a rejected request, inspect the HTTP status in the job. A successful
  upload alone does not prove authorization to promote.
- If CI disappears, the next cron runs read `~/.local/state/fps/protocol-pending.json`.
  With a healthy candidate, rollback waits for the attempt to finish, at least
  90 seconds for late alias changes, no other active deployment and fresh
  evidence of the old site and tag. Missing evidence keeps recovery pending.
  Never delete that record to force another release. Check Actions, the
  production domain, `client-live`, and `journalctl -t fps-rollout` together.
- A new site with a failed tag write keeps its matching server. Correct the
  cause, then use **Re-run all jobs** on the current main push. A partial
  rerun cannot authorize a fresh server switch. Each attempt can switch once.
- Keep Caddy and service configuration changes separate from protocol
  bumps. The worker compares the resolved Compose projects, including
  mounts, networks and environment. The only permitted transition adds
  the M118 server's 11-minute shutdown allowance. Every other effective
  configuration change holds the release. Recovery uses the previous
  manifest and image and never overwrites the stats volume.

## 6. End-to-end check

Before sharing the URL, prove the whole chain rather than each piece:

```sh
# On the T14: is the game protocol really reachable through TLS?
python3 tools/ws_smoke.py fps-server.yanzhenchen.ca 443
```

That speaks the real handshake and expects a `ServerWelcome` back. Then open
the Vercel URL, and confirm the HUD shows a non-zero player count and a
plausible RTT. If the page loads but never connects, the client is fine and
the problem is in §3/§4 — check `journalctl -u caddy -f`.

---

## Security posture — read this once

This puts a **hand-written C++ WebSocket frame parser on your home network's
edge**, reachable by anyone. That parser had an unbounded peer-controlled
length field until M20 (a declared length near 2^64 both wrapped an arithmetic
check and requested a 16-exabyte allocation); it is fixed and tested, but the
lesson is that this is prototype network code, not a hardened service. HTTP requests are
rate-limited by address. Profiles use bearer secrets. Admin actions require
an authorized profile and have separate rate limits. These controls do not
authenticate a person's identity or protect plaintext network traffic.

Browsers and desktop clients connect to Caddy over WSS. Use a certificate
trusted by your players' operating systems whose names include the public
hostname. Keep the unencrypted upstream hop to `fps_server` on the same
host or a private network. Never expose cleartext WS or ENet to carry
profile secrets or room codes over an untrusted network. See
[the desktop transport decision](decisions/0006-desktop-websocket.md).

The difference from a cloud VM is the blast radius: a compromised throwaway VM
costs you a VM, while the T14 sits inside your LAN. If that matters to you:

- The systemd unit already runs as an unprivileged user with
  `ProtectSystem=strict`, `ProtectHome`, `NoNewPrivileges`, `PrivateTmp` and a
  read-only `/opt/fps`, plus syscall and address-family restrictions and a
  memory cap.
- Put the T14 on a guest VLAN or an isolated SSID, so a foothold reaches
  nothing else.
- Prefer `--no-enet`: one listener instead of two.
- Path C (tunnel) exposes no inbound port at all, which is the strongest
  option here even when you are not forced into it by CGNAT.

Turning it off is `sudo systemctl stop fps-server`, and nothing about this
setup needs to run when you are not playing.

---

## Cloud VM instead

Nothing above is T14-specific except §0, §3 C and the lid settings. On a cloud
VM (an Oracle free-tier instance works) the same §1/§2/§3 A steps apply, with
two differences: open TCP 80/443 in the provider's security list or NSG as
well as the host firewall, and Oracle's images ship strict iptables, so use
`iptables -I INPUT ... && netfilter-persistent save` rather than `ufw`. A
fixed public IP means no dynamic DNS.

## Native distribution (no browser)

`scripts/package.sh` stages a `dist/fps-<os>-<arch>.zip` (client + server +
assets); native players connect to the host's IP on UDP 7777, which must be
forwarded and must not be behind CGNAT.
