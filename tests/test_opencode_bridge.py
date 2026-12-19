#!/usr/bin/env python3
"""Host tests for host/opencode_bridge.py pure logic and HTTP collection."""

from __future__ import annotations

import importlib.util
import json
import os
import sys
import threading
import unittest
import urllib.request
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "opencode_bridge", ROOT / "host" / "opencode_bridge.py"
)
assert SPEC and SPEC.loader
BRIDGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BRIDGE)


def sample_sessions():
    return [
        {
            "id": "ses_old",
            "title": "Old inactive task",
            "version": "1.0.0",
            "time": {"created": 1000, "updated": 1700000000000},
            "agent": "build",
            "model": {"id": "fallback-model"},
            "tokens": {"input": 100, "output": 20, "reasoning": 0},
        },
        {
            "id": "ses_new",
            "title": "Fix the \u4e2d\u6587 badge title that is deliberately much longer than allowed",
            "version": "1.2.3",
            "time": {"created": 1000, "updated": 1700000100000},
        },
        {
            "id": "ses_busy",
            "title": "Build firmware",
            "time": {"created": 1000, "updated": 1700000050000},
        },
    ]


def sample_messages():
    return {
        "ses_new": {
            "data": [
                {"info": {"role": "user", "time": {"created": 1}}, "parts": []},
                {
                    "info": {
                        "role": "assistant",
                        "agent": "plan",
                        "model": {"id": "claude-sonnet-4"},
                        "time": {"created": 10},
                        "tokens": {"input": 1000, "output": 500, "reasoning": 50},
                    },
                    "parts": [
                        {"type": "text", "text": "working"},
                        {"type": "tool", "name": "bash"},
                    ],
                },
                {
                    "info": {
                        "role": "assistant",
                        "agent": "build",
                        "model": {"id": "gpt-5.2"},
                        "time": {"created": 20},
                        "tokens": {"input": 2000, "output": 250, "reasoning": 0},
                    },
                    "parts": [{"type": "tool", "name": "read_file"}],
                },
            ]
        },
        "ses_busy": [
            {
                "info": {"role": "assistant", "agent": "build", "modelID": "gpt-5.2-mini",
                         "time": {"created": 5},
                         "tokens": {"input": 10, "output": 5}},
                "parts": [{"type": "tool", "name": "edit"}],
            }
        ],
    }


class SnapshotTest(unittest.TestCase):
    def test_sanitize_and_auth_header(self) -> None:
        self.assertEqual(BRIDGE.sanitize("  a\nb\tc\x01d\u00e9  ", 20), "a b c?d?")
        self.assertEqual(BRIDGE.sanitize("abcdef", 3), "abc")
        self.assertEqual(BRIDGE.sanitize(None, 5), "")
        self.assertEqual(BRIDGE.auth_header("s3cret"), "Basic b3BlbmNvZGU6czNjcmV0")

    def test_build_snapshot_mapping(self) -> None:
        snapshot = BRIDGE.build_snapshot(
            sample_sessions(),
            {"ses_busy": {"type": "busy"}, "ses_old": {"type": "retry"}},
            [
                {
                    "id": "per_1",
                    "sessionID": "ses_busy",
                    "permission": "bash",
                    "patterns": ["rm -rf build"],
                },
                {"id": "per_2", "sessionID": "ses_old", "permission": "edit", "patterns": []},
            ],
            [
                {
                    "id": "que_1",
                    "sessionID": "ses_new",
                    "questions": [
                        {"question": "Which target?", "header": "Target", "options": []}
                    ],
                }
            ],
            sample_messages(),
            seq=9,
            now=1700000200,
            host="devbox",
        )
        self.assertEqual(snapshot["type"], "snapshot")
        self.assertEqual(snapshot["v"], 1)
        self.assertEqual(snapshot["seq"], 9)
        self.assertEqual(snapshot["host"], "devbox")
        self.assertEqual(snapshot["oc"], "1.2.3")
        self.assertEqual(snapshot["overall"], BRIDGE.OVERALL_WAITING)
        self.assertEqual(snapshot["busy"], 2)
        self.assertEqual(snapshot["idle"], 1)
        self.assertEqual(snapshot["total"], 3)
        self.assertEqual(snapshot["tokens"], 2250 + 15 + 120)
        self.assertEqual([item["id"] for item in snapshot["sessions"]], ["ses_new", "ses_busy", "ses_old"])
        newest = snapshot["sessions"][0]
        self.assertEqual(newest["agent"], "build")
        self.assertEqual(newest["model"], "gpt-5.2")
        self.assertEqual(newest["tool"], "read_file")
        self.assertEqual(newest["tokens"], 2250)
        self.assertEqual(newest["state"], BRIDGE.SESSION_IDLE)
        self.assertEqual(newest["age"], 100)
        self.assertIn("??", newest["title"])
        self.assertNotIn("\u4e2d", newest["title"])
        self.assertLessEqual(len(newest["title"]), BRIDGE.LIMITS["session_title"])
        busy = snapshot["sessions"][1]
        self.assertEqual(busy["state"], BRIDGE.SESSION_BUSY)
        self.assertEqual(busy["tool"], "edit")
        old = snapshot["sessions"][2]
        self.assertEqual(old["state"], BRIDGE.SESSION_RETRY)
        self.assertEqual(old["agent"], "build")
        self.assertEqual(old["model"], "fallback-model")
        self.assertEqual([prompt["kind"] for prompt in snapshot["prompts"]], [0, 0, 1])
        self.assertEqual(snapshot["prompts"][0]["title"], "bash rm -rf build")

    def test_overall_priority_and_limits(self) -> None:
        sessions = sample_sessions()
        busy = BRIDGE.build_snapshot(
            sessions, {"ses_busy": {"type": "busy"}}, [], [], {}, seq=1, now=1700000200
        )
        self.assertEqual(busy["overall"], BRIDGE.OVERALL_WORKING)
        idle = BRIDGE.build_snapshot(sessions, {}, [], [], {}, seq=1, now=1700000200)
        self.assertEqual(idle["overall"], BRIDGE.OVERALL_IDLE)
        many_permissions = [
            {"id": f"per_{index}", "sessionID": "ses_busy", "permission": "bash", "patterns": []}
            for index in range(6)
        ]
        limited = BRIDGE.build_snapshot(sessions, {}, many_permissions, [], {}, seq=1, now=1700000200)
        self.assertEqual(len(limited["prompts"]), 3)
        self.assertLessEqual(len(limited["sessions"]), 3)

    def test_encode_and_chunk_line(self) -> None:
        snapshot = BRIDGE.build_snapshot(
            sample_sessions(), {}, [], [], sample_messages(), seq=1, now=1700000200, host="h"
        )
        line = BRIDGE.encode_snapshot(snapshot)
        self.assertNotIn("\n", line)
        line.encode("ascii")
        self.assertLess(len(line.encode("ascii")) + 1, BRIDGE.MAX_LINE_BYTES)
        chunks = BRIDGE.chunk_line(line, 244)
        self.assertEqual(b"".join(chunks).decode("ascii"), line + "\n")
        for chunk in chunks[:-1]:
            self.assertEqual(len(chunk), 244)
        with self.assertRaises(ValueError):
            BRIDGE.chunk_line(line, 0)
        with self.assertRaises(BRIDGE.BridgeError):
            BRIDGE.encode_snapshot({"type": "snapshot", "pad": "x" * BRIDGE.MAX_LINE_BYTES})


class FakeOpenCodeHandler(BaseHTTPRequestHandler):
    expected_auth = "Basic b3BlbmNvZGU6dGVzdHBhc3M="

    def log_message(self, format, *args):  # noqa: A002
        return

    def _send(self, payload, status=200):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):  # noqa: N802
        if self.headers.get("Authorization") != self.expected_auth:
            self._send({"error": "unauthorized"}, status=401)
            return
        path = self.path.split("?", 1)[0]
        if path == "/session":
            self._send(sample_sessions())
        elif path == "/session/status":
            self._send({"ses_busy": {"type": "busy"}})
        elif path == "/permission":
            self._send([{"id": "per_1", "sessionID": "ses_busy", "permission": "bash",
                         "patterns": ["ls"]}])
        elif path == "/question":
            self._send([])
        elif path == "/session/ses_new/message":
            self._send(sample_messages()["ses_new"])
        elif path == "/session/ses_busy/message":
            self._send(sample_messages()["ses_busy"])
        elif path == "/session/ses_old/message":
            self._send([])
        else:
            self._send({"error": "not found"}, status=404)


class BridgeClientTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.server = HTTPServer(("127.0.0.1", 0), FakeOpenCodeHandler)
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()
        cls.url = f"http://127.0.0.1:{cls.server.server_port}"

    @classmethod
    def tearDownClass(cls) -> None:
        cls.server.shutdown()
        cls.server.server_close()

    def test_collect_and_increment_seq(self) -> None:
        client = BRIDGE.BridgeClient(self.url, "testpass", seq_start=4)
        line = client.next_line(host="devbox")
        snapshot = json.loads(line)
        self.assertEqual(snapshot["seq"], 4)
        self.assertEqual(snapshot["host"], "devbox")
        self.assertEqual(snapshot["overall"], BRIDGE.OVERALL_WAITING)
        self.assertEqual(snapshot["sessions"][0]["model"], "gpt-5.2")
        self.assertEqual(client.next_line(host="devbox").split('"seq":', 1)[1][:3], "5,\"")
        self.assertEqual(client.seq, 6)

    def test_auth_required_and_missing_password(self) -> None:
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(BRIDGE.BridgeError):
                BRIDGE.BridgeClient(self.url)
        client = BRIDGE.BridgeClient(self.url, "wrongpass")
        with self.assertRaisesRegex(BRIDGE.BridgeError, "rejected authentication"):
            client.collect()
        client = BRIDGE.BridgeClient("http://127.0.0.1:1", "testpass", timeout=0.2)
        with self.assertRaisesRegex(BRIDGE.BridgeError, "cannot reach OpenCode server"):
            client.collect()

    def test_dry_run_cli_prints_snapshot(self) -> None:
        args = BRIDGE.parse_args(
            ["--url", self.url, "--password", "testpass", "--dry-run", "--once", "--host", "cli-host"]
        )
        client = BRIDGE.BridgeClient(base_url=args.url, password=args.password)
        import asyncio
        import io
        from contextlib import redirect_stdout

        output = io.StringIO()
        with redirect_stdout(output):
            code = asyncio.run(BRIDGE.run_bridge(args, client))
        self.assertEqual(code, 0)
        lines = output.getvalue().strip().splitlines()
        self.assertEqual(len(lines), 1)
        snapshot = json.loads(lines[0])
        self.assertEqual(snapshot["host"], "cli-host")
        self.assertEqual(snapshot["overall"], BRIDGE.OVERALL_WAITING)

    def test_dry_run_cli_reports_error(self) -> None:
        args = BRIDGE.parse_args(
            ["--url", "http://127.0.0.1:1", "--password", "testpass", "--dry-run", "--once"]
        )
        client = BRIDGE.BridgeClient(base_url=args.url, password="testpass", timeout=0.2)
        import asyncio
        import io
        from contextlib import redirect_stderr

        errors = io.StringIO()
        with redirect_stderr(errors):
            code = asyncio.run(BRIDGE.run_bridge(args, client))
        self.assertEqual(code, 1)
        self.assertIn("cannot reach OpenCode server", errors.getvalue())

    def test_ble_missing_dependency_or_scan_error_is_reported(self) -> None:
        args = BRIDGE.parse_args(["--password", "testpass", "--interval", "0.1"])
        self.assertEqual(args.interval, 0.1)
        with patch.dict(sys.modules, {"bleak": None}):
            with self.assertRaisesRegex(BRIDGE.BridgeError, "bleak is required"):
                BRIDGE.BleTransport("OpenCode-", 1.0)
        self.assertEqual(BRIDGE.main(["--interval", "0"]), 2)


if __name__ == "__main__":
    unittest.main()
