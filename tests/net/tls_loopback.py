"""Exercise the native WSS transport against a temporary loopback TLS server."""

import argparse
import base64
from contextlib import ExitStack
import hashlib
import os
from pathlib import Path
import select
import socket
import ssl
import subprocess
import tempfile


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def certificate(directory, openssl):
    # A config works with both macOS LibreSSL and OpenSSL. Only the DNS
    # name is certified. Connecting by numeric IP must fail even with trust.
    config = directory / "localhost.cnf"
    config.write_text(
        """[req]
prompt = no
distinguished_name = name
x509_extensions = extensions
[name]
CN = localhost
[extensions]
subjectAltName = DNS:localhost
basicConstraints = critical,CA:TRUE
keyUsage = critical,digitalSignature,keyEncipherment,keyCertSign
extendedKeyUsage = serverAuth
""",
        encoding="ascii",
    )
    cert = directory / "localhost.pem"
    key = directory / "key.pem"
    subprocess.run(
        [openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-sha256",
         "-days", "2", "-config", str(config), "-keyout", str(key), "-out", str(cert)],
        check=True, timeout=20, stderr=subprocess.PIPE,
    )
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(str(cert), str(key))
    return context, cert


def receive(sock, length):
    data = bytearray()
    while len(data) < length:
        chunk = sock.recv(length - len(data))
        check(chunk, "unexpected EOF in WebSocket frame")
        data.extend(chunk)
    return data


def upgrade(sock, bad_accept):
    header = bytearray()
    while b"\r\n\r\n" not in header:
        chunk = sock.recv(4096)
        check(chunk and len(header) + len(chunk) <= 16384, "missing or oversized upgrade")
        header.extend(chunk)
    lines = header.decode("ascii").split("\r\n")
    check(lines[0] == "GET /play?format=binary HTTP/1.1", "lost request path or query")
    fields = {}
    for line in lines[1:]:
        if not line:
            break
        name, value = line.split(":", 1)
        fields[name.lower()] = value.strip()
    check(fields["upgrade"].lower() == "websocket", "missing WebSocket upgrade")
    check(fields["sec-websocket-version"] == "13", "unexpected version")
    nonce = fields["sec-websocket-key"].encode("ascii")
    check(len(base64.b64decode(nonce, validate=True)) == 16, "invalid client nonce")
    # RFC 6455 section 4.2.2 computes this field over the base64 text.
    digest = hashlib.sha1(nonce + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest()
    accept = base64.b64encode(bytes(20) if bad_accept else digest)
    sock.sendall(
        b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
        b"Connection: Upgrade\r\nSec-WebSocket-Accept: " + accept + b"\r\n\r\n"
    )


def echo_hello(sock):
    opcode, size = receive(sock, 2)
    check(opcode == 0x82 and size & 0x80, "expected a masked binary hello")
    length = size & 0x7F
    check(0 < length < 126, "unexpected hello size")
    mask = receive(sock, 4)
    data = receive(sock, length)
    payload = bytes(value ^ mask[i % 4] for i, value in enumerate(data))
    check(b"FPS-TLS-TEST-123" in payload, "synthetic profile missing from decoded hello")
    sock.sendall(bytes([0x82, length]) + payload)


def listen(stack):
    # localhost may resolve to IPv6 first. Listen on both loopback addresses
    # where available without exposing a test certificate on other interfaces.
    ipv4 = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_STREAM))
    ipv4.bind(("127.0.0.1", 0))
    ipv4.listen(1)
    port = ipv4.getsockname()[1]
    listeners = [ipv4]
    if socket.has_ipv6:
        try:
            ipv6 = stack.enter_context(socket.socket(socket.AF_INET6, socket.SOCK_STREAM))
            ipv6.bind(("::1", port))
            ipv6.listen(1)
            listeners.append(ipv6)
        except OSError:
            pass  # IPv6 support in Python does not guarantee an active loopback interface.
    return listeners, port


def run_case(probe, context, cert, case):
    print("Checking", case, flush=True)
    handshake = []
    context.set_servername_callback(lambda sock, name, ctx: handshake.append(name))
    with ExitStack() as stack:
        listeners, port = listen(stack)
        host = "127.0.0.1" if case == "wrong hostname" else "localhost"
        args = [probe, f"wss://{host}:{port}/play?format=binary"]
        if case != "untrusted":
            args.extend(["--ca", str(cert)])
        args.append("--echo" if case == "trusted" else "--reject")
        env = dict(os.environ, no_proxy="localhost,127.0.0.1,::1", NO_PROXY="localhost,127.0.0.1,::1")
        with subprocess.Popen(args, env=env) as child:
            try:
                ready, _, _ = select.select(listeners, [], [], 10)
                check(ready, "client did not reach loopback")
                raw, _ = ready[0].accept()
                stack.enter_context(raw)
                raw.settimeout(10)
                if case in ("untrusted", "wrong hostname"):
                    # A refused TCP connection or timeout alone cannot prove
                    # verification. Observe the TLS hello and no HTTP bytes.
                    try:
                        with context.wrap_socket(raw, server_side=True) as tls:
                            check(not tls.recv(1), "HTTP data sent before peer verification")
                    except (ssl.SSLError, ConnectionResetError, BrokenPipeError):
                        pass
                    check(handshake, "client never sent a TLS hello")
                else:
                    tls = stack.enter_context(context.wrap_socket(raw, server_side=True))
                    check(handshake == ["localhost"], "missing or incorrect TLS server name")
                    upgrade(tls, bad_accept=case == "bad WebSocket accept")
                    if case == "trusted":
                        echo_hello(tls)
                check(child.wait(timeout=10) == 0, f"probe failed for {case}")
            finally:
                if child.poll() is None:
                    child.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe")
    parser.add_argument("openssl", nargs="?", default="openssl")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="fps_tls_") as tmp:
        context, cert = certificate(Path(tmp), args.openssl)
        for case in ("untrusted", "trusted", "wrong hostname", "bad WebSocket accept"):
            run_case(args.probe, context, cert, case)


if __name__ == "__main__":
    main()
