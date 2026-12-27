"""Exercise the production alert path offline with python3 -B tools/test_uptime.py."""

import io
import json
import os
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch
from urllib.error import HTTPError

if __package__:
    from . import uptime
else:
    import uptime


CLIENT = "https://client.invalid"
SERVER = "https://server.invalid"
STATUS = SERVER + "/status.json"
VERSION = CLIENT + "/version.json"
WASM = CLIENT + "/fps_client.wasm"
PAGE = CLIENT + "/"


class UptimeTests(unittest.TestCase):
    def setUp(self):
        self.responses = {
            PAGE: b"<canvas id=canvas></canvas><script src=fps_client.js></script>",
            VERSION: json.dumps({"protocol": 59, "commit": "a" * 40}).encode(),
            WASM: b"\0asm\1\0\0\0more bytes",
            STATUS: json.dumps({"phase": "playing", "players": [{"name": "DoNotPublish"}],
                                "map": "arena01", "protocol": 59}).encode(),
        }
        self.gets = []
        opener = patch.object(uptime, "build_opener")
        opener.start().return_value.open.side_effect = self.open
        self.addCleanup(opener.stop)
        sleeper = patch.object(uptime.time, "sleep")
        self.pause = sleeper.start()
        self.addCleanup(sleeper.stop)

    def open(self, request, timeout):
        self.assertEqual(timeout, 8)
        self.assertEqual(request.get_method(), "GET")
        self.assertFalse(request.has_header("Authorization"))
        if request.full_url == WASM:
            self.assertEqual(request.get_header("Range"), "bytes=0-7")
        self.gets.append(request.full_url)
        value = self.responses[request.full_url]
        if isinstance(value, Exception):
            raise value
        return io.BytesIO(value)

    def run_monitor(self, previous):
        output = io.StringIO()
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "summary")
            with patch.dict(os.environ, {"GITHUB_STEP_SUMMARY": str(path)}), redirect_stdout(output):
                code = uptime.monitor(CLIENT, SERVER, previous)
            report = path.read_text()
        self.assertIn(report, output.getvalue())
        self.assertNotIn("DoNotPublish", output.getvalue())
        return code, output.getvalue()

    def test_healthy_probes_never_join_or_publish_player_data(self):
        code, message = self.run_monitor(None)
        self.assertEqual(code, 0)
        self.assertEqual(self.gets, [PAGE, VERSION, WASM, STATUS])
        self.assertNotIn("::", message)
        self.pause.assert_not_called()

    def test_sustained_outage_then_recovery_and_quiet_next_check(self):
        healthy = self.responses[STATUS]
        self.responses[STATUS] = HTTPError(STATUS, 503, "\n::notice::DoNotPublish", {}, None)
        code, message = self.run_monitor("success")
        self.assertEqual(code, 1)
        self.assertEqual(message.count("::error"), 1)
        self.assertIn("Server HTTP 503", message)
        self.assertEqual(self.gets.count(STATUS), 3)
        self.assertEqual(self.pause.call_count, 2)
        self.pause.assert_called_with(60)
        self.responses[STATUS] = healthy
        code, message = self.run_monitor("failure")
        self.assertEqual(code, 0)
        self.assertIn("::notice title=FPS recovered", message)
        self.assertNotIn("recovered", self.run_monitor("success")[1])

    def test_short_disconnect_recovers_without_alert(self):
        page = self.responses[PAGE]
        self.responses[PAGE] = TimeoutError("DoNotPublish")
        self.pause.side_effect = lambda delay: self.responses.update({PAGE: page})
        code, message = self.run_monitor("success")
        self.assertEqual(code, 0)
        self.assertIn("Client TimeoutError", message)
        self.assertNotIn("::error", message)
        self.pause.assert_called_once_with(60)

    def test_staged_protocol_change_has_time_to_finish(self):
        version = self.responses[VERSION]
        self.responses[VERSION] = version.replace(b"59", b"58")
        self.pause.side_effect = lambda delay: self.responses.update({VERSION: version})
        code, message = self.run_monitor("success")
        self.assertEqual(code, 0)
        self.assertIn("Protocol mismatch", message)
        self.responses[VERSION] = version.replace(b"59", b"58")
        self.pause.side_effect = None
        self.assertEqual(self.run_monitor("success")[0], 1)

    def test_successful_http_status_with_bad_content_fails(self):
        for url, response in (
            (PAGE, b"<html>parking page</html>"),
            (WASM, b"<canvas>"),
            (VERSION, b'{"protocol": 59}'),
            (STATUS, b'{"protocol": 59}'),
            (STATUS, b'{"protocol": true}'),
            (STATUS, b"[]"),
            (STATUS, b"\xff\xffDoNotPublish"),
        ):
            with self.subTest(url=url), patch.dict(self.responses, {url: response}):
                self.assertEqual(self.run_monitor("success")[0], 1)

    def test_uses_only_public_tls_origins(self):
        self.assertEqual(uptime.origin(CLIENT + "/", "https"), CLIENT)
        self.assertEqual(uptime.origin("wss://server.invalid:443", "wss"), SERVER + ":443")
        for url in ("ws://server.invalid", "wss://user@server.invalid", "wss://server.invalid/other",
                    "wss://server.invalid?token=bad", "wss://server.invalid#frag", "wss://server.invalid:65536"):
            with self.assertRaises(ValueError):
                uptime.origin(url, "wss")


if __name__ == "__main__":
    unittest.main()
