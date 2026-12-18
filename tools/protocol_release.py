"""T14's server-first release worker. Invoked once a minute from user cron.

Only a waiting, tested push to main can initiate a switch. Keep the ordinary
updater's checkout, stamp and client-live intact until publication is proven.
Persist the transaction *before* changing Docker, including across reboots.
"""

from __future__ import annotations

import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
from dataclasses import asdict, dataclass
from datetime import datetime

from release_request import REPO, active_request

HOME = Path.home()
STATE = HOME / ".local/state/fps"
STAMP = STATE / "deployed-commit"
PENDING = STATE / "protocol-pending.json"
ATTEMPT = STATE / "protocol-attempt"
LOCAL = "fps-server:local"
CANDIDATE = "fps-server:pending"
SITE = "https://fps.yanzhenchen.ca/version.json"
COMPOSE_FILE = "deploy/compose.yaml"


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def run(*args, timeout=25, input_text=None):
    return subprocess.run(args, check=True, timeout=timeout, input=input_text,
                          stdin=subprocess.DEVNULL if input_text is None else None,
                          stdout=subprocess.PIPE, text=True).stdout.strip()


def save(path, data):
    # Write a complete record before replacing a stamp that another timer reads.
    with tempfile.NamedTemporaryFile(dir=STATE, delete=False) as stream:
        stream.write(data)
        stream.flush()
        os.fsync(stream.fileno())
    os.replace(stream.name, path)
    fd = os.open(STATE, os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def commit(sha):
    require(re.fullmatch("[a-f0-9]{40}", sha), "invalid commit")
    return sha


def remote():
    main, tag = "refs/heads/main", "refs/tags/client-live"
    refs = run("git", "ls-remote", "--refs", "origin", main, tag)
    pairs = [line.split("\t") for line in refs.splitlines()]
    require(len(pairs) == 2, "missing main or client-live")
    by_name = {name: commit(sha) for sha, name in pairs}
    return by_name[main], by_name[tag]


def fetch_main():
    # The systemd updater merges origin/main after checking it. Never move
    # that ref or its FETCH_HEAD out from under it.
    run("git", "fetch", "--quiet", "--no-tags", "--no-write-fetch-head", "--refmap=",
        "origin", "main")


def protocol(sha):
    header = run("git", "show", f"{commit(sha)}:game/shared/protocol.h")
    version, = re.findall(r"^inline constexpr std::uint16_t kProtocolVersion = (\d+);", header, re.M)
    require(0 < int(version) <= 65535, "invalid protocol")
    return int(version)


def published():
    site = json.loads(run("curl", "-fsS", "--max-time", "12", "-H", "Cache-Control: no-cache", SITE))
    require(type(site["protocol"]) is int, "invalid site protocol")
    return commit(site["commit"]), site["protocol"]


def checkout():
    require(run("systemctl", "show", "fps-autodeploy.service", "-p", "ActiveState", "--value")
            == "inactive", "ordinary updater is busy or failed")
    require(run("git", "branch", "--show-current") == "main"
            and not run("git", "status", "--porcelain"), "expected a clean main checkout")
    return run("git", "rev-parse", "HEAD")


def image(name):
    return run("docker", "image", "inspect", "--format", "{{.Id}}", name)


def running():
    return run("docker", "inspect", "--format", "{{.Image}}", "fps-server")


def healthy(expected):
    require(running() == image(LOCAL) == expected, "unexpected server image")
    require(run("docker", "inspect", "--format", "{{.State.Health.Status}}", "fps-server")
            == "healthy", "server health check failed")
    require(run("docker", "inspect", "--format", "{{.State.Running}}", "fps-caddy")
            == "true", "proxy is down")


def compose(sha, *args, timeout=25):
    # Keep the running checkout and its deployment stamp together. Feed the
    # approved revision's manifest on stdin, resolving binds and .env exactly
    # as if that manifest were already checked out in deploy/.
    directory = Path("deploy").resolve()
    manifest = run("git", "show", f"{commit(sha)}:{COMPOSE_FILE}")
    return run("docker", "compose", "--project-directory", str(directory),
               "--env-file", str(directory / ".env"), "-f", "-", *args,
               input_text=manifest, timeout=timeout)


def validate_stack(previous, target):
    run("git", "diff", "--quiet", previous, target, "--", "deploy/Caddyfile.docker")
    # M118 adds just the shutdown grace period. Compare the complete resolved
    # configurations privately, including project name, paths, network, proxy,
    # privileges, volumes and environment. Never print resolved credentials.
    old = json.loads(compose(previous, "config", "--format", "json"))
    new = json.loads(compose(target, "config", "--format", "json"))
    if old != new:
        server = old["services"]["server"]
        grace = new["services"]["server"].get("stop_grace_period")
        require("stop_grace_period" not in server and grace in ("11m", "11m0s", "660s"),
                "unexpected shutdown policy change")
        server["stop_grace_period"] = grace
        require(old == new, "other service configuration changed")


def switch(target, revision):
    run("docker", "image", "tag", target, LOCAL)
    compose(revision, "up", "-d", "--no-build", "--no-deps", "--wait", "--wait-timeout",
            "90", "server", timeout=780)
    healthy(target)


def build(sha):
    # No checkout changes or ignored files (especially deploy/.env) in the context.
    with tempfile.TemporaryFile() as context:
        subprocess.run(["git", "-c", "tar.umask=0022", "archive", sha], check=True,
                       stdout=context, timeout=60)
        context.seek(0)
        subprocess.run(["docker", "build", "-q", "-t", CANDIDATE, "-f", "deploy/Dockerfile", "-"],
                       check=True, stdin=context, timeout=480)
    return image(CANDIDATE)


def backup():
    # Read only. Neither success nor rollback overwrites the persistent volume.
    stats = subprocess.run(["docker", "exec", "fps-server", "sh", "-ec",
                            "f=/var/lib/fps/stats.bin; if test -e $f; then cat $f; fi"],
                           check=True, timeout=15, stdout=subprocess.PIPE).stdout
    if stats:
        save(STATE / "stats-before-protocol.bin", stats)


@dataclass(frozen=True)
class Release:
    target: str
    previous: str
    live: str
    request: str
    old_image: str
    new_image: str
    started: int


def original(release):
    return (checkout() == release.previous == STAMP.read_text().strip()
            and published() == (release.live, protocol(release.previous)))


def rollback(release):
    require(original(release) and remote()[1] == release.live,
            "cannot prove the previous client is still live, retaining pending state")
    # Recovery may start with no container if compose was interrupted.
    require(image(LOCAL) in (release.old_image, release.new_image), "image changed independently")
    switch(release.old_image, release.previous)
    PENDING.unlink()
    print("Restored the previous healthy server", release.previous)


def finished(release):
    # A short restart or slow probe alone is never a reason to roll back.
    if time.time() - release.started < 90:
        return False
    run_id, attempt = release.request.split(":")
    path = f"repos/{REPO}/actions/runs/{run_id}/attempts/{attempt}"
    job = json.loads(run("gh", "api", "--hostname", "github.com", "-H",
                         "Cache-Control: no-cache", path))
    require(job["head_sha"] == release.target and job["id"] == int(run_id)
            and job["run_attempt"] == int(attempt), "wrong release attempt")
    if job["status"] != "completed":
        return False
    # A CLI timeout can leave a promotion finishing asynchronously.
    completed = datetime.fromisoformat(job["updated_at"].replace("Z", "+00:00"))
    if time.time() - completed.timestamp() < 90:
        return False
    # A newer push or rerun might be about to promote against this same
    # candidate. Give every in-progress deploy-web its chance to finish.
    path = f"repos/{REPO}/actions/workflows/ci.yml/runs?branch=main&event=push&status=in_progress&per_page=100"
    runs = json.loads(run("gh", "api", "--hostname", "github.com", path))
    require(runs["total_count"] == len(runs["workflow_runs"]), "incomplete run list")
    for active in runs["workflow_runs"]:
        path = f"repos/{REPO}/actions/runs/{int(active['id'])}/jobs?per_page=100"
        jobs = json.loads(run("gh", "api", "--hostname", "github.com", path))
        require(jobs["total_count"] == len(jobs["jobs"]), "incomplete job list")
        if any(j["name"] == "deploy-web" and j["status"] == "in_progress" for j in jobs["jobs"]):
            return False
    return True


def reconcile(release):
    """Recover a pending switch even if the Actions runner or worker disappeared."""
    head = checkout()
    stamp = STAMP.read_text().strip()
    site, version = published()
    _, live = remote()
    if live == site and version == protocol(release.target):
        fetch_main()
        run("git", "merge-base", "--is-ancestor", release.target, live)
        require(protocol(live) == version, "client-live does not match public version")
        require(checkout() == head and STAMP.read_text().strip() == stamp
                and remote()[1] == live, "updater advanced during confirmation")
        if stamp == release.previous:
            require(head in (release.previous, release.target), "checkout advanced independently")
            if running() == image(LOCAL) == release.old_image:
                # The normal timer may have rolled back its own failed rebuild.
                switch(release.new_image, release.target)
            healthy(release.new_image)
            run("git", "merge", "--ff-only", release.target)
            save(STAMP, (release.target + "\n").encode())
        else:
            # The ordinary timer can also finish once the receipt is published.
            require(stamp == head and protocol(stamp) == version, "updater changed the checkout")
            run("git", "merge-base", "--is-ancestor", release.target, stamp)
            healthy(image(LOCAL))
        PENDING.unlink()
        print("Confirmed server and public client on protocol", version)
    elif site == live == release.live:
        try:
            healthy(release.new_image)
        except (RuntimeError, subprocess.CalledProcessError):
            # Recover an interrupted compose even when nobody is left to
            # handle its exit status. Do not wait for the CI timeout.
            rollback(release)
            return
        if finished(release):
            rollback(release)
    elif time.time() - release.started > 1560:
        # A new site with a lost receipt must keep its compatible server.
        raise RuntimeError("pending release unresolved, check site, client-live and Actions")


def start(target, live, previous, request):
    fetch_main()
    for sha in (previous, live):
        run("git", "merge-base", "--is-ancestor", sha, target)
    # An installed worker can be prepared before review. Neither a PR head
    # nor a changed worker on main can authorize that installed copy.
    for name in ("protocol_release.py", "release_request.py"):
        require(run("git", "rev-parse", f"{target}:tools/{name}")
                == run("git", "hash-object", str(Path(__file__).with_name(name))),
                "installed worker differs from main, review and reinstall")
    require(protocol(target) > protocol(previous) == protocol(live),
            "expected a forward bump from a matching published pair")
    validate_stack(previous, target)
    old = image(LOCAL)
    healthy(old)
    require(checkout() == previous and published() == (live, protocol(live))
            and remote() == (target, live), "base release changed before build")
    print("Preparing", target, "for Actions attempt", request)
    candidate = build(target)
    require(candidate != old, "candidate did not change")
    run("docker", "image", "tag", old, "fps-server:previous")
    backup()
    release = Release(target, previous, live, request, old, candidate, int(time.time()))
    healthy(old)
    require(original(release) and active_request(target) == request and remote() == (target, live),
            "release superseded, expired or no longer authorized")
    require(checkout() == previous == STAMP.read_text().strip(), "deployment changed during checks")
    healthy(old)
    save(ATTEMPT, (request + "\n").encode())
    save(PENDING, json.dumps(asdict(release)).encode())
    try:
        # The old release determines how long its matches can drain. Start
        # the replacement only if the same job is still waiting afterwards.
        compose(previous, "stop", "server", timeout=690)
        require(active_request(target, finishing=request) == request and
                remote() == (target, live) and original(release),
                "release changed during drain")
        switch(candidate, target)
    except (RuntimeError, OSError, subprocess.SubprocessError):
        rollback(release)
        raise
    print("Candidate is healthy, awaiting publication of", target)


def tick():
    if PENDING.exists():
        reconcile(Release(**json.loads(PENDING.read_text())))
        return
    previous = commit(STAMP.read_text().strip())
    target, live = remote()
    if target in (previous, live):
        return
    request = active_request(target)
    if request and (not ATTEMPT.exists() or ATTEMPT.read_text().strip() != request):
        start(target, live, previous, request)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="read-only installation check")
    args = parser.parse_args()
    # Normal checkout permissions must allow the unprivileged container user
    # to read assets after the next ordinary build. save() creates private files.
    os.umask(0o022)
    os.environ["GIT_TERMINAL_PROMPT"] = "0"
    os.chdir(HOME / "GitHub/FPS")
    require(run("git", "remote", "get-url", "origin") == f"https://github.com/{REPO}.git",
            "unexpected deployment repository")
    if args.check:
        previous = commit(STAMP.read_text().strip())
        target, live = remote()
        require(checkout() == previous and published() == (live, protocol(previous)),
                "checkout, stamp or public site mismatch")
        healthy(image(LOCAL))
        run("gh", "api", "--hostname", "github.com", f"repos/{REPO}/actions/workflows/ci.yml",
            "--jq", ".id")
        print("Read-only check passed, main", target, "deployed", previous, "client", live)
        return
    with (STATE / "protocol.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return
        tick()


if __name__ == "__main__":
    try:
        main()
    except (KeyError, OSError, RuntimeError, ValueError, subprocess.SubprocessError) as exc:
        print("Protocol release held:", exc, file=sys.stderr)
        sys.exit(1)
