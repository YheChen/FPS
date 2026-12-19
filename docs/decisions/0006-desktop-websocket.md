# 0006 — Desktop WebSocket and TLS

## Context

Desktop clients need to reach the same Caddy endpoint as browsers.
The original [stack decision](0001-technology-stack.md) left ENet
unencrypted. A connection now carries persistent profile credentials,
private room codes and administrator actions.

## Decision

Use the same binary WebSocket messages as the browser. Build a static,
SHA-256-pinned libcurl with WebSocket support for the desktop targets.
Its multi interface advances connection setup in the normal event pump.
The [connect-only API](https://curl.se/libcurl/c/CURLOPT_CONNECT_ONLY.html)
keeps the easy handle attached for subsequent binary frames. We bound
queued sends, work per poll and assembled messages, preserve partial
writes and reassemble fragmented binary messages.

Use [system trust](https://curl.se/docs/sslcerts.html) through Schannel
on Windows, Apple SecTrust with statically linked OpenSSL on macOS and
OpenSSL's default runtime trust paths on Linux. This keeps certificate
updates with the OS and avoids shipping a frozen CA file. Verify peers and
hostnames on every TLS connection. Disable redirects. Check the 101 response,
Upgrade, Connection and Sec-WebSocket-Accept before signalling Connected.
The test harness supplies a temporary trust anchor. No game flag disables
verification or changes that anchor.

## Consequences

This adds a C dependency on desktop, and OpenSSL development files are
needed on Unix. One shared state machine covers all three platforms.
TCP head-of-line blocking applies to snapshots as well as reliable events.
Caddy sees decrypted traffic, so its upstream connection must stay private.
Explicit `ws://` and ENet remain available for trusted networks. The
game never switches to them after a failed secure connection. No new
wire format, listener, server dependency or browser transport is needed.
