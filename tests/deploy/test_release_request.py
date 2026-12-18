"""Offline tests for the T14 release request. Run python3 tests/deploy/test_release_request.py."""

import json
import subprocess
import sys
import unittest
from datetime import datetime, timezone
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import release_request as request

SHA = "da8351969f68da9bff1b39cef726650f0d517175"
START = datetime(2026, 12, 18, 5, 24, 54, tzinfo=timezone.utc).timestamp()
BUILD_NAMES = [
    "build-and-test (ubuntu-latest)", "web", "build-and-test (windows-latest)",
    "format-check", "deploy-build (ubuntu)", "webrtc", "sanitizers",
    "deploy-build (fedora)", "docker", "build-and-test (macos-latest)",
]


def response(payload):
    return subprocess.CompletedProcess(["gh"], 0, stdout=json.dumps(payload).encode())


class WorkflowContractTest(unittest.TestCase):
    def test_host_can_recognize_workflow(self):
        workflow = Path(__file__).resolve().parents[2] / ".github/workflows/ci.yml"
        deploy = workflow.read_text().split("  deploy-web:\n", 1)[1].split("  deploy-build:\n", 1)[0]
        for name in request.PREREQUISITES | {request.WAIT}:
            self.assertEqual(deploy.count(f"- name: {name}\n"), 1, name)
        sequence = ["tools/publish_gate.sh plan", "tools/release_site.sh stage",
                    "tools/publish_gate.sh wait", "tools/publish_gate.sh check",
                    "tools/release_site.sh promote", "cmp -s dist/version.json",
                    "tools/publish_gate.sh mark"]
        positions = [deploy.index(step) for step in sequence]
        self.assertEqual(positions, sorted(positions))
        self.assertIn("needs: [build-and-test, sanitizers, webrtc, web, deploy-build, docker, format-check]", deploy)
        self.assertIn("github.event_name == 'push' && github.ref == 'refs/heads/main'", deploy)


class ReleaseRequestTest(unittest.TestCase):
    def setUp(self):
        mock = patch.object(subprocess, "run")
        self.gh = mock.start()
        self.addCleanup(mock.stop)
        clock = patch.object(request.time, "time", return_value=START + 30)
        self.now = clock.start()
        self.addCleanup(clock.stop)

        # Use the shape of a main push rerun, with the proposed deploy steps.
        success = {"status": "completed", "conclusion": "success"}
        running = {"status": "in_progress", "conclusion": None}
        identity = {"run_attempt": 2, "head_branch": "main", "head_sha": SHA}
        self.run = dict(identity, **running, id=50228755716, event="push", path=".github/workflows/ci.yml",
                        repository={"full_name": "YheChen/FPS"}, head_repository={"full_name": "YheChen/FPS"})
        self.runs = {"total_count": 1, "workflow_runs": [self.run]}
        self.stage = dict(success, name="Stage production client without assigning domains", number=5)
        self.plan = dict(success, name="Plan the client release", number=6)
        self.wait = dict(running, name="Wait for the protocol upgrade", number=7,
                         started_at="2026-12-18T05:24:54Z", completed_at=None)
        self.steps = [dict(success, name="Set up job", number=1), self.stage, self.plan, self.wait,
                      dict(name="Promote", number=8, status="pending", conclusion=None)]
        self.deploy = dict(identity, **running, run_id=self.run["id"], id=100, name="deploy-web",
                           steps=self.steps, completed_at=None)
        self.jobs = [self.deploy] + [
            dict(identity, **success, run_id=self.run["id"], id=i, name=name)
            for i, name in enumerate(BUILD_NAMES, 101)
        ]
        self.attempt = {"total_count": 11, "jobs": self.jobs}

    def read(self, final=None, *, finishing=None):
        self.gh.reset_mock()
        self.gh.side_effect = [response(self.runs), response(self.attempt),
                               response(self.runs if final is None else final)]
        return request.active_request(SHA, finishing=finishing)

    def test_full_rerun(self):
        self.assertEqual(self.read(), "50228755716:2")
        prefix = "repos/YheChen/FPS/actions/"
        runs = prefix + f"workflows/ci.yml/runs?branch=main&event=push&head_sha={SHA}&per_page=100"
        jobs = prefix + "runs/50228755716/attempts/2/jobs?per_page=100"
        self.assertEqual([call.args[0][-1] for call in self.gh.call_args_list], [runs, jobs, runs])
        for call in self.gh.call_args_list:
            args = call.args[0]
            self.assertEqual(args[:6], ["gh", "api", "--hostname", "github.com", "--method", "GET"])
            self.assertNotIn("--cache", args)
            self.assertTrue(call.kwargs["check"])
            self.assertLessEqual(call.kwargs["timeout"], 10)

    def test_invalid_sha_never_queried(self):
        for sha in (None, "", "main", SHA[:7], SHA + "\n", SHA + "&event=pull_request", "g" * 40):
            with self.subTest(sha=sha):
                self.assertIsNone(request.active_request(sha))
        self.gh.assert_not_called()

    def reject_fields(self, record, **changes):
        for key, value in changes.items():
            with self.subTest(key=key, value=value), patch.dict(record, {key: value}):
                self.assertIsNone(self.read())

    def test_wrong_run(self):
        self.reject_fields(self.run, event="pull_request", path=".github/workflows/other.yml",
                           head_branch="dev", head_sha="b" * 40, id=0, run_attempt=True,
                           repository={"full_name": "other/FPS"}, head_repository=None,
                           status="completed", conclusion="cancelled")

    def test_rerun_or_cancellation_during_jobs_read(self):
        for changed in ({"run_attempt": 3}, {"id": 50228755717},
                        {"status": "completed", "conclusion": "cancelled"}):
            with self.subTest(changed=changed):
                final = dict(self.runs, workflow_runs=[dict(self.run, **changed)])
                self.assertIsNone(self.read(final))

    def test_no_cached_permission(self):
        self.assertIsNotNone(self.read())
        self.wait.update(status="completed", conclusion="success")
        self.assertIsNone(self.read())

    def test_no_incomplete_paginated_or_ambiguous_evidence(self):
        self.reject_fields(self.runs, total_count=101, workflow_runs=[self.run, self.run])
        self.reject_fields(self.attempt, total_count=12, jobs=self.jobs[:-1])
        self.reject_fields(self.runs, total_count=True, workflow_runs=[])
        self.reject_fields(self.attempt, total_count=11.0, jobs=self.jobs + [self.deploy])
        self.reject_fields(self.jobs[1], name="deploy-web", id=self.jobs[2]["id"])
        self.reject_fields(self.jobs[1], name=self.jobs[2]["name"])
        self.reject_fields(self.jobs[1], name="extra green job")
        self.reject_fields(self.deploy, name="deploy-preview")

    def test_builds_must_all_pass(self):
        for job in self.jobs[1:]:
            with self.subTest(job=job["name"]):
                self.reject_fields(job, status="in_progress", conclusion="skipped")
                self.reject_fields(job, conclusion="failure")
        with patch.dict(self.attempt, jobs=[self.deploy], total_count=1):
            self.assertIsNone(self.read())

    def test_jobs_from_other_runs_attempts_or_shas(self):
        for job in (self.deploy, self.jobs[1]):
            self.reject_fields(job, run_id=2024, run_attempt=1, head_sha="f" * 40, head_branch="dev")
            self.reject_fields(job, run_attempt=2.0, run_id="50228755716", id=False)
            with patch.dict(job):
                del job["run_attempt"]
                self.assertIsNone(self.read())

    def test_job_and_wait_must_still_be_running(self):
        for item in (self.deploy, self.wait):
            self.reject_fields(item, status="completed", conclusion="failure", completed_at="done")
            self.reject_fields(item, status="queued")
        self.reject_fields(self.wait, name="Wait for the protocol upgrade ")
        self.reject_fields(self.steps[-1], status="in_progress")

    def test_require_both_successes_before_wait(self):
        for step in (self.plan, self.stage):
            self.reject_fields(step, status="queued", name="different", conclusion=None, number=9)
            self.reject_fields(step, conclusion="skipped")
            self.reject_fields(step, conclusion="failure")
            self.reject_fields(self.deploy, steps=[s for s in self.steps if s != step])
        self.reject_fields(self.deploy, steps=[self.stage, dict(self.wait, number=6),
                                               dict(self.plan, number=7)])
        self.reject_fields(self.wait, number=6)

    def test_duplicate_or_missing_steps(self):
        for step in (self.plan, self.stage, self.wait):
            self.reject_fields(self.deploy, steps=self.steps + [dict(step, number=9)])
        self.reject_fields(self.deploy, steps=self.steps[:3])
        self.reject_fields(self.deploy, steps=None)

    def test_ten_minute_window(self):
        for age, allowed in [(-1, False), (0, True), (599.99, True), (600, False), (1199, False)]:
            with self.subTest(age=age):
                self.now.return_value = START + age
                self.assertEqual(self.read() is not None, allowed)
        for stamp in (None, 42, "", "2026-12-18T05:24:54", "2026-13-01T05:24:53Z"):
            self.reject_fields(self.wait, started_at=stamp)
        del self.wait["started_at"]
        self.assertIsNone(self.read())

    def test_only_current_attempt_can_finish_an_existing_drain(self):
        self.now.return_value = START + 1300
        self.assertIsNone(self.read())
        self.assertIsNone(self.read(finishing="50228755716:1"))
        self.assertIsNone(self.read(finishing="999:2"))
        self.assertEqual(self.read(finishing="50228755716:2"), "50228755716:2")
        self.now.return_value = START + 1350
        self.assertIsNone(self.read(finishing="50228755716:2"))

    def test_gh_errors_and_bad_json_at_each_read(self):
        for error in (FileNotFoundError(), subprocess.TimeoutExpired("gh", 10),
                      subprocess.CalledProcessError(1, "gh"), response({}), response(None),
                      subprocess.CompletedProcess(["gh"], 0, stdout=b"{bad JSON")):
            for index in range(3):
                with self.subTest(error=error, index=index):
                    replies = [response(self.runs), response(self.attempt), response(self.runs)]
                    replies[index] = error
                    self.gh.side_effect = replies
                    self.assertIsNone(request.active_request(SHA))


if __name__ == "__main__":
    unittest.main()
