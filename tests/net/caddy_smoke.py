"""Smoke test the desktop WSS transport. Local by default, no trust-store writes.

Build fps_client, fps_server and tls_probe, then run
  python3 tests/net/caddy_smoke.py --build build
  xvfb-run -a python3 tests/net/caddy_smoke.py --build build --desktop  # Linux
  python3 tests/net/caddy_smoke.py --build build --live  # separate anonymous check
"""
import argparse
import os
from pathlib import Path
import select
import socket
import socketserver
import subprocess
import tempfile
import threading
import time
from contextlib import contextmanager

HOST = "127.0.0.1"
LIVE = "wss://fps-server.yanzhenchen.ca"
TOKEN = b"FPS-TLS-TEST-123"  # Synthetic 16-byte value shared with tls_probe.
ROOT = Path(__file__).resolve().parents[2]


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def checked(command, directory, **env):
    result = subprocess.run(command, cwd=directory, env={**os.environ, **env},
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=75)
    output = result.stdout.replace(TOKEN, b"[test profile]").replace(TOKEN.hex().encode(), b"[test profile]")
    require(result.returncode == 0, f"{command[0]} failed ({result.returncode})\n"
            + output[-1500:].decode(errors="replace"))
    return output


def desktop_join(build, work, url, *, spectator):
    # A hosted Mac may draw only a few frames per second while compiling
    # shaders. Keep pumping the real desktop connection past its initial
    # 12-second handshake deadline, including time to process the welcome.
    command = [build / "game/fps_client", "--connect", url, "--quality", "off",
               "--no-vsync", "--run-seconds", "30"]
    env = dict(FPS_USER_DATA_DIR=str(work), SDL_AUDIO_DRIVER="dummy", LIBGL_ALWAYS_SOFTWARE="1")
    if spectator:
        command.extend(["--watch", "1", "--name", "Guest"])
    else:
        (work / "fps_settings.cfg").write_text(f"profile_secret={TOKEN.hex()}\n")
        command.extend(["--name", "Loopback"])
        env["SSL_CERT_FILE"] = str(work / "cert.pem")
    output = checked(command, work, **env)
    expected = b"Welcome: player 255 " if spectator else b"Welcome: player "
    if expected not in output:
        lines = [line for line in output.decode(errors="replace").splitlines()
                 if any(word in line for word in ("WebSocket", "WARN", "ERROR", "Welcome", "connect", "quitting"))]
        raise RuntimeError("desktop client did not join\n" + "\n".join(lines[-16:]))


def free_port():
    with socket.socket() as sock:
        sock.bind((HOST, 0))
        return sock.getsockname()[1]


@contextmanager
def service(command, port, directory):
    # Isolate Caddy's config/data and the game's moderation, stats and replay files.
    env = {**os.environ, "HOME": str(directory), "XDG_CONFIG_HOME": str(directory / "config"),
           "XDG_DATA_HOME": str(directory / "data")}
    with subprocess.Popen(command, cwd=directory, env=env, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        try:
            end = time.monotonic() + 20
            while process.poll() is None and time.monotonic() < end:
                try:
                    with socket.create_connection((HOST, port), .5):
                        break
                except OSError:
                    time.sleep(.05)
            else:
                raise RuntimeError(f"{command[0]} failed to start on port {port}")
            yield
            require(process.poll() is None, f"{command[0]} stopped unexpectedly")
        finally:
            if process.poll() is None:
                process.terminate()
            try:
                output, _ = process.communicate(timeout=8)
            except subprocess.TimeoutExpired:
                process.kill()
                output, _ = process.communicate()
            require(TOKEN not in output and TOKEN.hex().encode() not in output,
                    f"{command[0]} logged a profile token")
            if process.returncode:
                print(output[-1500:].decode(errors="replace"))


@contextmanager
def tap(upstream):
    """Relay connections on loopback. Only the client direction stays in memory."""
    captures = []

    class Relay(socketserver.BaseRequestHandler):
        def handle(self):
            data = bytearray()
            captures.append(data)
            with socket.create_connection((HOST, upstream), 5) as backend:
                peers = {self.request: backend, backend: self.request}
                try:
                    while True:
                        ready, _, _ = select.select(list(peers), [], [], 15)
                        if not ready:
                            return
                        for source in ready:
                            block = source.recv(65536)
                            if not block:
                                return
                            if source is self.request:
                                data.extend(block)
                                if len(data) > 1024 * 1024:
                                    return
                            peers[source].sendall(block)
                except (ConnectionError, TimeoutError):
                    # Either endpoint may close as soon as the probe has its answer.
                    return

    with socketserver.ThreadingTCPServer((HOST, 0), Relay) as server:
        thread = threading.Thread(target=server.serve_forever, args=(.05,))
        thread.start()
        try:
            yield server.server_address[1], captures
        finally:
            server.shutdown()
            thread.join()


def verify_tls(data):
    # Searching for a profile alone would also pass on plain WS, since WebSocket
    # clients mask their payloads. Require ClientHello and encrypted records too.
    require(data[:2] == b"\x16\x03" and data[5:6] == b"\x01", "missing TLS ClientHello")
    for forbidden in (b"GET /", b"Sec-WebSocket-Key:", TOKEN, TOKEN.hex().encode()):
        require(forbidden not in data, "cleartext in the client-to-Caddy stream")
    offset = 0
    application = False
    while offset < len(data):
        header = data[offset:offset+5]
        require(len(header) == 5 and header[0] in (20, 21, 22, 23) and header[1] == 3,
                "invalid TLS record header")
        size = int.from_bytes(header[3:5], "big")
        require(0 < size <= 18432 and offset + 5 + size <= len(data), "incomplete TLS record")
        application |= header[0] == 23
        offset += 5 + size
    require(application, "missing encrypted application data")


def verify_hello(data):
    # A positive control behind Caddy. Decode only the first, short, masked
    # binary frame and check that the game actually sent our synthetic profile.
    header, delim, frame = data.partition(b"\r\n\r\n")
    require(delim and header.startswith(b"GET ") and len(frame) >= 6, "missing WS upgrade")
    size = frame[1] & 127
    require(frame[0] == 0x82 and frame[1] & 128 and size < 126 and len(frame) >= 6 + size,
            "invalid first WebSocket frame")
    payload = bytes(b ^ frame[2 + i % 4] for i, b in enumerate(frame[6:6+size]))
    require(len(payload) >= 4 and payload[0] == 1, "missing game ClientHello")
    start = 4 + payload[3]  # message, u16 version, str name, then QuickPlay and profile
    require(payload[start:start+18] == b"\x00\x10" + TOKEN, "synthetic profile was not sent")


def local(build, work, desktop):
    (work / "assets").symlink_to(ROOT / "assets", target_is_directory=True)
    (work / "cert.cnf").write_text("""[req]
prompt=no
distinguished_name=name
x509_extensions=leaf
[name]
CN=localhost
[leaf]
subjectAltName=DNS:localhost,IP:127.0.0.1
basicConstraints=critical,CA:FALSE
keyUsage=critical,digitalSignature,keyEncipherment
extendedKeyUsage=serverAuth
""")
    checked(["openssl", "req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
             "-config", "cert.cnf", "-keyout", "key.pem", "-out", "cert.pem"], work)
    cert = work / "cert.pem"
    game = free_port()
    server = [build / "game/fps_server", "--no-enet", "--ws-port", str(game), "--bots", "0",
              "--map", "maps/arena01.glb", "--mode", "tdm"]
    with service(server, game, work), tap(game) as (upstream, plain):
        port = free_port()
        (work / "Caddyfile").write_text(f"""{{
    admin off
    auto_https off
    default_sni localhost
}}
https://:{port} {{
    bind {HOST}
    tls cert.pem key.pem
    reverse_proxy {HOST}:{upstream}
}}
""")
        with service(["caddy", "run", "--config", "Caddyfile"], port, work):
            probe = build / "tests/tls_probe"
            # Pair the refusal with a success on precisely the same endpoint.
            with tap(port) as (proxy, records):
                url = f"wss://{HOST}:{proxy}"
                checked([probe, url, "--reject"], work)
                require(len(records) == 1 and records[0][:2] == b"\x16\x03" and not plain,
                        "expected refusal during TLS, before the WebSocket upgrade")
                checked([probe, url, "--ca", cert], work)
                if desktop:
                    desktop_join(build, work, url, spectator=False)
    count = 2 if desktop else 1
    require(len(plain) == count and len(records) == count + 1, "unexpected connection count")
    for encrypted, forwarded in zip(records[1:], plain):
        verify_tls(encrypted)
        verify_hello(forwarded)
        print(f"{len(encrypted)} TLS bytes checked, synthetic profile confirmed only behind Caddy")
    print("Untrusted certificate refused and trusted native WebSocket join verified")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("--desktop", action="store_true", help="also launch fps_client")
    parser.add_argument("--live", action="store_true", help="only probe the public server as a guest")
    args = parser.parse_args()
    build = args.build.resolve()
    with tempfile.TemporaryDirectory(prefix="fps-tls-") as tmp:
        if args.live:
            # No settings file, test CA or token. The live server may lag the PR's protocol.
            result = checked([build / "tests/tls_probe", LIVE, "--guest"], Path(tmp))
            print(result.decode(errors="replace").strip())
            if args.desktop and b"ServerWelcome" in result:
                work = Path(tmp)
                (work / "assets").symlink_to(ROOT / "assets", target_is_directory=True)
                desktop_join(build, work, LIVE, spectator=True)
                print("Desktop spectator joined over WSS")
        else:
            local(build, Path(tmp), args.desktop)


if __name__ == "__main__":
    main()
