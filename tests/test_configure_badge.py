#!/usr/bin/env python3
"""Host tests for host/configure_badge.py pure logic."""

from __future__ import annotations

import contextlib
import importlib.util
import io
import json
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "configure_badge", ROOT / "host" / "configure_badge.py"
)
assert SPEC and SPEC.loader
CONFIGURE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CONFIGURE)


class ConfigureBadgeTest(unittest.TestCase):
    def test_build_full_config_line(self) -> None:
        line = CONFIGURE.build_config_line(
            wifi_ssid="Home 5G",
            wifi_password="p@ssword",
            opencode_url="http://192.168.1.20:4096",
            opencode_password="secret",
            interval=5,
        )
        self.assertTrue(line.endswith("}"))
        self.assertNotIn("\n", line)
        payload = json.loads(line)
        self.assertEqual(payload["type"], "config")
        self.assertEqual(payload["v"], 1)
        self.assertEqual(payload["wifi_ssid"], "Home 5G")
        self.assertEqual(payload["wifi_password"], "p@ssword")
        self.assertEqual(payload["opencode_url"], "http://192.168.1.20:4096")
        self.assertEqual(payload["opencode_password"], "secret")
        self.assertEqual(payload["interval"], 5)

    def test_clear_and_unicode(self) -> None:
        line = CONFIGURE.build_config_line(clear_wifi=True, clear_opencode=True)
        self.assertEqual(json.loads(line)["clear_wifi"], True)
        self.assertEqual(json.loads(line)["clear_opencode"], True)
        unicode_line = CONFIGURE.build_config_line(wifi_ssid="Café")
        self.assertEqual(json.loads(unicode_line)["wifi_ssid"], "Café")
        self.assertTrue(unicode_line.isascii())

    def test_validation(self) -> None:
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line()
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line(wifi_ssid="x" * 33)
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line(wifi_password="x" * 65)
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line(opencode_url="https://example.com")
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line(opencode_url="http://192.168.1.20:4096/" + "x" * 120)
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line(opencode_password="x" * 129)
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line(interval=0)
        with self.assertRaises(CONFIGURE.ConfigError):
            CONFIGURE.build_config_line(interval=3601)

    def test_redaction_and_ack(self) -> None:
        line = CONFIGURE.build_config_line(
            wifi_password="wifipass",
            opencode_password="ocpass",
            opencode_url="http://10.0.0.2:4096",
        )
        redacted = CONFIGURE.redact_config_line(line)
        self.assertNotIn("wifipass", redacted)
        self.assertNotIn("ocpass", redacted)
        self.assertEqual(json.loads(redacted)["wifi_password"], "***")
        self.assertEqual(CONFIGURE.parse_config_ack(
            {"type": "config_ack", "v": 1, "ok": True}), (True, ""))
        self.assertEqual(CONFIGURE.parse_config_ack(
            {"type": "config_ack", "v": 1, "ok": False, "error": "invalid config"}),
            (False, "invalid config"))
        self.assertFalse(CONFIGURE.parse_config_ack({"type": "ack"})[0])

    def test_dry_run_hides_passwords(self) -> None:
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            rc = CONFIGURE.main([
                "--wifi-ssid", "Home",
                "--wifi-password", "wifipass",
                "--opencode-url", "http://10.0.0.2:4096",
                "--opencode-password", "ocpass",
                "--dry-run",
            ])
        self.assertEqual(rc, 0)
        printed = output.getvalue()
        self.assertNotIn("wifipass", printed)
        self.assertNotIn("ocpass", printed)
        self.assertIn("***", printed)


if __name__ == "__main__":
    unittest.main()
