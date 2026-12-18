"""Exercise the release worker against real Git histories and an isolated fake host."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(TOOLS))
import protocol_release as worker

run = worker.run
REQUEST = "8765:2"


class ProtocolReleaseTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cwd = Path.cwd()
        try:
            os.chdir(cls.tmp.name)
            run("git", "init", "-q", "-b", "main", "origin")
            os.chdir("origin")
            run("git", "config", "user.name", "Test")
            run("git", "config", "user.email", "test@example.invalid")
            Path("tools").mkdir()
            for name in ("protocol_release.py", "release_request.py"):
                shutil.copyfile(TOOLS / name, "tools/" + name)
            header = Path("game/shared/protocol.h")
            header.parent.mkdir(parents=True)
            Path("deploy").mkdir()
            for version in (42, 43, 44):
                server = {"image": "fps-server:local"}
                if version > 42:
                    server["stop_grace_period"] = "11m0s"
                Path("deploy/compose.yaml").write_text(json.dumps({"services": {"server": server}}))
                header.write_text(f"inline constexpr std::uint16_t kProtocolVersion = {version};\n")
                run("git", "add", ".")
                run("git", "commit", "-qm", str(version))
            cls.previous = run("git", "rev-parse", "HEAD~2")
            cls.target = run("git", "rev-parse", "HEAD~1")
            cls.newer = run("git", "rev-parse", "HEAD")
            run("git", "tag", "client-live", cls.previous)
            run("git", "branch", "deployed", cls.previous)
            run("git", "switch", "--detach", "-q", cls.newer)
            run("git", "branch", "-f", "main", cls.target)
        finally:
            os.chdir(cwd)

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.addCleanup(os.chdir, Path.cwd())
        os.chdir(directory.name)
        state = Path.cwd()
        shutil.copytree(Path(self.tmp.name) / "origin", "remote")
        run("git", "clone", "-q", "-b", "deployed", "remote", "host")
        os.chdir("host")
        run("git", "branch", "-m", "main")
        paths = dict(STATE=state, STAMP=state / "stamp", PENDING=state / "pending",
                     ATTEMPT=state / "attempt")
        paths["STAMP"].write_text(self.previous + "\n")
        self.site = {"commit": self.previous, "protocol": 42}
        self.images = {worker.LOCAL: "old", worker.CANDIDATE: "candidate"}
        self.running = "old"
        self.switches = []
        self.stops = []
        self.started_configs = []
        self.new_config_override = {}
        self.timer = "inactive"
        self.bad = set()
        self.status = "in_progress"
        self.completed = "1970-01-01T02:46:40Z"
        self.another_deploy = False
        self.clock = 10000
        for stub in (patch.multiple(worker, **paths), patch.object(worker, "run", self.command),
                     patch.object(worker.time, "time", lambda: self.clock)):
            stub.start()
            self.addCleanup(stub.stop)
        self.request = self.mock("active_request", REQUEST)
        self.build = self.mock("build", "candidate")
        self.backup = self.mock("backup", None)

    def mock(self, name, value):
        stub = patch.object(worker, name, return_value=value)
        self.addCleanup(stub.stop)
        return stub.start()

    def command(self, *args, **kwargs):
        if args[0] == "git":
            return run(*args, **kwargs)
        if args[0] == "curl":
            return json.dumps(self.site)
        if args[0] == "gh":
            if "status=in_progress" in args[-1]:
                active = [{"id": 22}] if self.another_deploy else []
                return json.dumps(dict(total_count=len(active), workflow_runs=active))
            if "/runs/22/jobs" in args[-1]:
                return json.dumps(dict(total_count=1, jobs=[dict(name="deploy-web", status="in_progress")]))
            self.assertTrue(args[-1].endswith("/runs/8765/attempts/2"))
            return json.dumps(dict(status=self.status, head_sha=self.target, id=8765,
                                   run_attempt=2, updated_at=self.completed))
        if args[0] == "systemctl":
            return self.timer
        if args[:3] == ("docker", "image", "inspect"):
            return self.images[args[-1]]
        if args[:3] == ("docker", "image", "tag"):
            self.images[args[-1]] = args[-2]
            return ""
        if args[:2] == ("docker", "inspect"):
            return {"{{.Image}}": self.running, "{{.State.Running}}": "true",
                    "{{.State.Health.Status}}": "unhealthy" if self.running in self.bad
                    else "healthy"}[args[-2]]
        if args[:2] == ("docker", "compose"):
            self.assertEqual(args[2:8], ("--project-directory", str(Path("deploy").resolve()),
                                        "--env-file", str(Path("deploy/.env").resolve()), "-f", "-"))
            manifest = json.loads(kwargs["input_text"])
            server = manifest["services"]["server"]
            if "config" in args:
                if "stop_grace_period" in server:
                    server.update(self.new_config_override)
                return json.dumps(manifest)
            self.assertTrue(worker.PENDING.exists())
            if "stop" in args:
                self.assertEqual(args[-2:], ("stop", "server"))
                self.assertGreater(kwargs["timeout"], 660)
                self.stops.append(self.running)
                self.running = None
                return ""
            self.started_configs.append(server)
            self.assertIn("--no-build", args)
            self.assertIn("--wait", args)
            self.running = self.images[worker.LOCAL]
            self.switches.append(self.running)
            return ""
        self.fail(f"unexpected command {args}")

    def confirmed(self, sha):
        self.assertEqual(run("git", "rev-parse", "HEAD"), sha)
        self.assertEqual(worker.STAMP.read_text().strip(), sha)
        self.assertFalse(worker.PENDING.exists())

    def publish(self):
        self.site = {"commit": self.target, "protocol": 43}
        run("git", "-C", "../remote", "update-ref", "refs/tags/client-live", self.target)

    def test_commit_only_after_public_receipt(self):
        worker.tick()
        self.assertEqual(self.switches, ["candidate"])
        self.assertEqual(worker.STAMP.read_text().strip(), self.previous)
        self.assertEqual(worker.remote(), (self.target, self.previous))
        self.assertEqual(self.images["fps-server:previous"], "old")
        self.backup.assert_called_once()
        self.publish()
        worker.tick()
        self.confirmed(self.target)
        worker.tick()
        self.assertEqual(self.switches, ["candidate"])

    def test_drain_rechecks_authorization_and_uses_new_manifest(self):
        worker.tick()
        self.assertEqual(self.stops, ["old"])
        self.assertEqual(self.started_configs[0]["stop_grace_period"], "11m0s")
        self.request.assert_called_with(self.target, finishing=REQUEST)
        self.assertEqual(self.running, "candidate")

    def test_cancelled_drain_restarts_original_with_original_config(self):
        self.request.side_effect = [REQUEST, REQUEST, None]
        with self.assertRaisesRegex(RuntimeError, "changed during drain"):
            worker.tick()
        self.assertEqual(self.stops, ["old"])
        self.assertEqual(self.switches, ["old"])
        self.assertNotIn("stop_grace_period", self.started_configs[0])
        self.confirmed(self.previous)

    def test_unrelated_compose_changes_always_hold(self):
        for config in ({"stop_grace_period": "5s"}, {"image": "other"},
                       {"privileged": True}, {"volumes": ["changed"]}):
            self.new_config_override = config
            with self.subTest(config=config), self.assertRaises(RuntimeError):
                worker.tick()
        self.build.assert_not_called()
        self.assertFalse(self.stops)
        self.confirmed(self.previous)

    def test_identical_stack_still_allowed(self):
        worker.validate_stack(self.target, self.newer)

    def test_recover_interrupted_commit(self):
        worker.tick()
        self.publish()
        run("git", "merge", "--ff-only", self.target)
        worker.tick()
        self.confirmed(self.target)

    def test_timer_finished_first(self):
        worker.tick()
        self.publish()
        run("git", "merge", "--ff-only", self.target)
        worker.STAMP.write_text(self.target)
        worker.tick()
        self.confirmed(self.target)
        self.assertEqual(self.switches, ["candidate"])

    def test_cancel_with_old_site_rolls_back_once(self):
        worker.tick()
        self.clock += 100
        worker.tick()
        self.assertEqual(self.switches, ["candidate"])
        self.status = "completed"
        worker.tick()
        self.confirmed(self.previous)
        worker.tick()
        self.assertEqual(self.switches, ["candidate", "old"])
        self.build.assert_called_once()

    def test_grace_period_starts_on_completion(self):
        worker.tick()
        self.clock += 180
        self.status = "completed"
        self.completed = "1970-01-01T02:49:40Z"
        worker.tick()
        self.assertEqual(self.switches, ["candidate"])
        self.clock += 91
        worker.tick()
        self.confirmed(self.previous)

    def test_new_waiting_deploy_uses_current_candidate(self):
        worker.tick()
        self.clock += 100
        self.status = "completed"
        self.another_deploy = True
        worker.tick()
        self.assertEqual(self.switches, ["candidate"])
        self.assertTrue(worker.PENDING.exists())

    def test_timer_restored_wrong_image(self):
        worker.tick()
        self.publish()
        self.running = self.images[worker.LOCAL] = "old"
        worker.tick()
        self.confirmed(self.target)
        self.assertEqual(self.running, "candidate")

    def test_new_site_without_tag_preserves_compatible_server(self):
        worker.tick()
        self.site = {"commit": self.target, "protocol": 43}
        self.clock += 1600
        self.status = "completed"
        with self.assertRaises(RuntimeError):
            worker.tick()
        self.assertTrue(worker.PENDING.exists())
        self.assertEqual(self.switches, ["candidate"])
        self.publish()
        worker.tick()
        self.confirmed(self.target)

    def test_failed_health_check_restores_image(self):
        self.bad.add("candidate")
        with self.assertRaises(RuntimeError):
            worker.tick()
        self.confirmed(self.previous)
        self.assertEqual(self.switches, ["candidate", "old"])

    def test_failed_rollback_retains_recovery_record(self):
        self.bad.add("candidate")
        with patch.object(worker, "rollback", side_effect=RuntimeError):
            with self.assertRaises(RuntimeError):
                worker.tick()
        self.assertTrue(worker.PENDING.exists())
        self.clock += 100
        self.status = "completed"
        worker.tick()
        self.confirmed(self.previous)
        self.assertEqual(self.running, "old")

    def test_superseded_during_build(self):
        def supersede(_):
            run("git", "-C", "../remote", "update-ref", "refs/heads/main", self.newer)
            return "candidate"
        self.build.side_effect = supersede
        with self.assertRaises(RuntimeError):
            worker.tick()
        self.assertFalse(self.switches)
        self.confirmed(self.previous)

    def test_wrong_attempt_after_build(self):
        self.request.side_effect = [REQUEST, "8765:3"]
        with self.assertRaises(RuntimeError):
            worker.tick()
        self.assertFalse(self.switches)
        self.confirmed(self.previous)

    def test_unapproved_request(self):
        self.request.return_value = None
        worker.tick()
        self.build.assert_not_called()
        self.confirmed(self.previous)

    def test_dirty_or_busy_host_or_unverified_site(self):
        self.timer = "activating"
        with self.assertRaises(RuntimeError):
            worker.tick()
        self.timer = "inactive"
        self.site["protocol"] = 41
        with self.assertRaises(RuntimeError):
            worker.tick()
        self.site["protocol"] = 42
        Path("user-work").touch()
        with self.assertRaises(RuntimeError):
            worker.tick()
        self.build.assert_not_called()
        self.confirmed(self.previous)

    def test_changed_worker_cannot_authorize(self):
        copy = worker.STATE / "protocol_release.py"
        copy.write_text("changed worker")
        with patch.object(worker, "__file__", str(copy)):
            with self.assertRaisesRegex(RuntimeError, "installed worker differs"):
                worker.tick()
        self.build.assert_not_called()
        self.assertFalse(self.switches)


if __name__ == "__main__":
    unittest.main()
