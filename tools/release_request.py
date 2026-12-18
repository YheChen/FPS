"""Read the short-lived request from deploy-web for the server to upgrade first.

The T14 polls GitHub with its own gh session. Nothing is cached or written to
the repository, and an unavailable or inconsistent API means no permission.
"""

from __future__ import annotations

import json
import re
import subprocess
import time
from datetime import datetime, timezone

REPO = "YheChen/FPS"
BUILDS = {
    "build-and-test (ubuntu-latest)", "build-and-test (macos-latest)",
    "build-and-test (windows-latest)", "sanitizers", "webrtc", "web",
    "deploy-build (fedora)", "deploy-build (ubuntu)", "docker", "format-check",
}
PREREQUISITES = {"Stage production client without assigning domains", "Plan the client release"}
WAIT = "Wait for the protocol upgrade"


def _page(path: str, key: str, count: int) -> list[dict]:
    # Both results must fit one page. Never select a candidate from a partial
    # response, or join pages that may have changed between reads.
    result = subprocess.run(
        ["gh", "api", "--hostname", "github.com", "--method", "GET",
         "-H", "Cache-Control: no-cache", f"repos/{REPO}/actions/{path}"],
        check=True, timeout=10, stdin=subprocess.DEVNULL, capture_output=True,
    )
    data = json.loads(result.stdout)
    items = data[key]
    if (type(data["total_count"]) is not int or data["total_count"] != count
            or not isinstance(items, list) or len(items) != count
            or not all(isinstance(item, dict) for item in items)):
        raise ValueError("incomplete or ambiguous Actions response")
    return items


def _positive(value: object) -> bool:
    return type(value) is int and value > 0


def _run(sha: str) -> tuple[int, int] | None:
    path = f"workflows/ci.yml/runs?branch=main&event=push&head_sha={sha}&per_page=100"
    run, = _page(path, "workflow_runs", 1)
    if (run["repository"]["full_name"] == run["head_repository"]["full_name"] == REPO
            and run["path"] == ".github/workflows/ci.yml" and run["event"] == "push"
            and run["head_branch"] == "main" and run["head_sha"] == sha
            and run["status"] == "in_progress" and run["conclusion"] is None
            and _positive(run["id"]) and _positive(run["run_attempt"])):
        return run["id"], run["run_attempt"]
    return None


def _successful(item: dict) -> bool:
    return item["status"] == "completed" and item["conclusion"] == "success"


def _waiting_since(job: dict) -> float | None:
    if (job["status"] != "in_progress" or job["conclusion"] is not None
            or job["completed_at"] is not None or not isinstance(job["steps"], list)):
        return None
    previous = 0
    passed = set()
    started = None
    for step in job["steps"]:
        number = step["number"]
        if not _positive(number) or number <= previous:
            return None
        previous = number
        name = step["name"]
        if name in PREREQUISITES:
            if name in passed or not _successful(step):
                return None
            passed.add(name)
        elif name == WAIT:
            if (started is not None or passed != PREREQUISITES or step["status"] != "in_progress"
                    or step["conclusion"] is not None or step["completed_at"] is not None):
                return None
            stamp = datetime.strptime(step["started_at"], "%Y-%m-%dT%H:%M:%SZ")
            started = stamp.replace(tzinfo=timezone.utc).timestamp()
        elif step["status"] == "in_progress":
            return None
    return started


def active_request(sha: str, *, finishing: str | None = None) -> str | None:
    """Authorize a drain for ten minutes. Only that attempt may finish it."""
    if not isinstance(sha, str) or not re.fullmatch("[0-9a-f]{40}", sha):
        return None
    try:
        request = _run(sha)
        if request is None:
            return None
        run_id, attempt = request
        # Use the numbered attempt. The default jobs endpoint can include
        # successes from earlier attempts when only failed jobs were re-run.
        path = f"runs/{run_id}/attempts/{attempt}/jobs?per_page=100"
        jobs = _page(path, "jobs", len(BUILDS) + 1)
        if ({job["name"] for job in jobs} != BUILDS | {"deploy-web"}
                or len({job["id"] for job in jobs}) != len(jobs)):
            return None
        for job in jobs:
            if (not _positive(job["id"]) or not _positive(job["run_id"])
                    or not _positive(job["run_attempt"]) or job["run_id"] != run_id
                    or job["run_attempt"] != attempt or job["head_sha"] != sha
                    or job["head_branch"] != "main"):
                return None
            if job["name"] in BUILDS and not _successful(job):
                return None
        started = _waiting_since(next(job for job in jobs if job["name"] == "deploy-web"))
        # A cancellation or rerun during the jobs read invalidates that read.
        identity = f"{run_id}:{attempt}"
        if finishing is not None and finishing != identity:
            return None
        # Allow for an 11-minute stop, with time left for startup and probes.
        limit = 1350 if finishing is not None else 600
        if started is not None and _run(sha) == request and 0 <= time.time() - started < limit:
            return identity
    except (OSError, subprocess.SubprocessError, KeyError, TypeError, ValueError, OverflowError,
            RecursionError):
        # gh missing, offline, timed out, or returned unusable evidence.
        return None
    return None
