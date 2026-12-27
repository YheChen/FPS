#!/usr/bin/env python3
"""Read-only production checks. No game, profile, or leaderboard requests."""

import json
import os
import re
import time
from http.client import HTTPException
from urllib.error import HTTPError
from urllib.request import HTTPRedirectHandler, Request, build_opener


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def origin(value, scheme):
    if not re.fullmatch(scheme + r"://[a-zA-Z0-9.-]+(?::[1-9][0-9]{0,4})?/?", value):
        raise ValueError(f"expected a {scheme} origin")
    host = value.split("://")[1].rstrip("/")
    if ":" in host and int(host.split(":")[1]) > 65535:
        raise ValueError("invalid port")
    return "https://" + host


def fetch(url, size=262144):
    headers = {"Cache-Control": "no-cache", "Accept-Encoding": "identity"}
    if url.endswith(".wasm"):
        headers["Range"] = "bytes=0-7"
    request = Request(url, headers=headers)
    # Some CDNs ignore Range. Read only the header even on a 200 response.
    with build_opener(NoRedirect).open(request, timeout=8) as response:
        return response.read(size)


def version(url):
    data = json.loads(fetch(url))
    number = data.get("protocol") if isinstance(data, dict) else None
    if type(number) is not int or not 1 <= number <= 65535:
        raise ValueError("invalid protocol")
    return data


def check_client(base):
    page = fetch(base + "/")
    if b"<canvas" not in page or b"fps_client.js" not in page:
        raise ValueError("invalid client page")
    release = version(base + "/version.json")
    commit = release.get("commit")
    if not isinstance(commit, str) or not re.fullmatch("[a-f0-9]{40}", commit):
        raise ValueError("invalid release metadata")
    if fetch(base + "/fps_client.wasm", 8) != b"\0asm\1\0\0\0":
        raise ValueError("missing WebAssembly module")
    return release["protocol"]


def check_server(base):
    status = version(base + "/status.json")
    if (not isinstance(status.get("players"), list)
            or status.get("phase") not in ("warmup", "playing", "ended")
            or not isinstance(status.get("map"), str) or not status["map"]):
        raise ValueError("invalid match status")
    return status["protocol"]


def sample(client, server):
    # Only fixed diagnostics and validated numbers reach workflow commands.
    # In particular, status.json can contain arbitrary player names.
    failures = []
    versions = []
    for name, check, base in (("Client", check_client, client), ("Server", check_server, server)):
        try:
            versions.append(check(base))
        except HTTPError as error:
            failures.append(f"{name} HTTP {error.code}")
        except (OSError, HTTPException) as error:
            failures.append(f"{name} {type(error).__name__}")
        except (ValueError, RecursionError):
            failures.append(f"{name} invalid response")
    if failures:
        return False, ", ".join(failures)
    if versions[0] != versions[1]:
        return False, f"Protocol mismatch (client {versions[0]}, server {versions[1]})"
    return True, f"Client and server online on protocol {versions[0]}"


def monitor(client, server, previous):
    lines = []
    for attempt in range(1, 4):
        ok, detail = sample(client, server)
        lines.append(f"- Sample {attempt} — {detail}")
        if ok:
            break
        if attempt < 3:
            time.sleep(60)

    if not ok:
        title = "FPS unavailable for three consecutive samples"
        print(f"::error title={title}::{detail}")
    elif previous == "failure":
        title = "FPS recovered"
        print(f"::notice title={title}::{detail}")
    else:
        title = "FPS available"
    report = "\n".join([f"### {title}", "", *lines])
    print(report)
    if path := os.getenv("GITHUB_STEP_SUMMARY"):
        with open(path, "a", encoding="utf-8") as summary:
            print(report, file=summary)
    return 0 if ok else 1


if __name__ == "__main__":
    client_url = origin(os.environ["FPS_CLIENT_URL"], "https")
    server_url = origin(os.environ["FPS_WEB_SERVER_URL"], "wss")
    raise SystemExit(monitor(client_url, server_url, os.getenv("FPS_PREVIOUS_UPTIME")))
