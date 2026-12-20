#!/usr/bin/env python3
"""Configure Wi-Fi and OpenCode server settings on the OpenCode badge over BLE.

Settings are sent as one JSON line over the encrypted Nordic UART Service (NUS)
RX characteristic and stored in the badge's NVS. Pair/bond the badge from the
host operating system's Bluetooth UI first (the badge shows a six-digit passkey).

Examples:
    python3 host/configure_badge.py --wifi-ssid HomeWiFi \\
        --wifi-password 'secret' \\
        --opencode-url http://192.168.1.20:4096 \\
        --opencode-password "$OPENCODE_SERVER_PASSWORD"

    python3 host/configure_badge.py --clear-wifi
    python3 host/configure_badge.py --clear-opencode
"""

from __future__ import annotations

import argparse
import asyncio
import getpass
import importlib.util
import json
import os
import sys
from pathlib import Path
from typing import Any

DEFAULT_DEVICE_PREFIX = "OpenCode-"
DEFAULT_SCAN_TIMEOUT = 8.0
CONFIG_TIMEOUT = 10.0
MAX_LINE_BYTES = 3072

WIFI_SSID_MAX = 32
WIFI_PASSWORD_MAX = 64
OPENCODE_URL_MAX = 128
OPENCODE_PASSWORD_MAX = 128
INTERVAL_MIN = 1
INTERVAL_MAX = 3600

NUS_SERVICE_UUID = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
NUS_RX_UUID = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
NUS_TX_UUID = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"


class ConfigError(RuntimeError):
    pass


def _utf8_len(value: str) -> int:
    return len(value.encode("utf-8"))


def build_config_line(
    *,
    wifi_ssid: str | None = None,
    wifi_password: str | None = None,
    opencode_url: str | None = None,
    opencode_password: str | None = None,
    interval: int | None = None,
    clear_wifi: bool = False,
    clear_opencode: bool = False,
) -> str:
    """Builds and validates the JSON config line sent to the badge."""
    payload: dict[str, Any] = {"type": "config", "v": 1}
    if clear_wifi:
        payload["clear_wifi"] = True
    if clear_opencode:
        payload["clear_opencode"] = True
    if wifi_ssid is not None:
        if _utf8_len(wifi_ssid) == 0:
            raise ConfigError("Wi-Fi SSID must not be empty (use --clear-wifi to remove it)")
        if _utf8_len(wifi_ssid) > WIFI_SSID_MAX:
            raise ConfigError(f"Wi-Fi SSID must be at most {WIFI_SSID_MAX} bytes")
        payload["wifi_ssid"] = wifi_ssid
    if wifi_password is not None:
        if _utf8_len(wifi_password) > WIFI_PASSWORD_MAX:
            raise ConfigError(f"Wi-Fi password must be at most {WIFI_PASSWORD_MAX} bytes")
        payload["wifi_password"] = wifi_password
    if opencode_url is not None:
        if opencode_url:
            if _utf8_len(opencode_url) > OPENCODE_URL_MAX:
                raise ConfigError(f"OpenCode URL must be at most {OPENCODE_URL_MAX} bytes")
            if not opencode_url.startswith("http://"):
                raise ConfigError("OpenCode URL must start with http:// (LAN HTTP)")
            if any(ord(c) <= 0x20 or ord(c) >= 0x7F for c in opencode_url):
                raise ConfigError("OpenCode URL contains unsupported characters")
        payload["opencode_url"] = opencode_url
    if opencode_password is not None:
        if _utf8_len(opencode_password) > OPENCODE_PASSWORD_MAX:
            raise ConfigError(f"OpenCode password must be at most {OPENCODE_PASSWORD_MAX} bytes")
        payload["opencode_password"] = opencode_password
    if interval is not None:
        if interval < INTERVAL_MIN or interval > INTERVAL_MAX:
            raise ConfigError(f"Interval must be between {INTERVAL_MIN} and {INTERVAL_MAX} seconds")
        payload["interval"] = int(interval)
    if len(payload) <= 2:
        raise ConfigError("no settings to send")
    line = json.dumps(payload, separators=(",", ":"), ensure_ascii=True)
    if len(line.encode("ascii")) + 1 > MAX_LINE_BYTES:
        raise ConfigError("config line exceeds the badge message limit")
    return line


def redact_config_line(line: str) -> str:
    payload = json.loads(line)
    for key in ("wifi_password", "opencode_password"):
        if key in payload:
            payload[key] = "***"
    return json.dumps(payload, separators=(",", ":"), ensure_ascii=True)


def parse_config_ack(message: Any) -> tuple[bool, str]:
    if not isinstance(message, dict):
        return False, "invalid response"
    if message.get("type") != "config_ack" or message.get("v") != 1:
        return False, "unexpected response"
    ok = message.get("ok")
    if ok is True:
        return True, ""
    error = message.get("error")
    return False, str(error) if error else "badge rejected config"


def load_bridge_module():
    path = Path(__file__).resolve().parent / "opencode_bridge.py"
    spec = importlib.util.spec_from_file_location("opencode_bridge", path)
    if spec is None or spec.loader is None:
        raise ConfigError("could not load opencode_bridge.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ConfigBle:
    """Minimal bleak transport for sending one config line and reading the ack."""

    def __init__(self, device_prefix: str, scan_timeout: float) -> None:
        self.device_prefix = device_prefix
        self.scan_timeout = scan_timeout
        self.client: Any = None
        self.rx: Any = None
        self.ack_event = asyncio.Event()
        self.ack: tuple[bool, str] | None = None

    async def connect(self) -> None:
        try:
            import bleak  # noqa: F401
        except ImportError as error:
            raise ConfigError(
                "bleak is required; install with: python3 -m pip install bleak"
            ) from error
        from bleak import BleakClient, BleakScanner

        devices = await BleakScanner.discover(timeout=self.scan_timeout)
        target = None
        for device in devices:
            if (device.name or "").startswith(self.device_prefix):
                target = device
                break
        if target is None:
            raise ConfigError(
                f"no BLE device named {self.device_prefix}* found; keep the badge powered "
                "and pair it from this computer first"
            )
        self.client = BleakClient(target.address, timeout=self.scan_timeout)
        try:
            await self.client.connect()
        except Exception as error:
            raise ConfigError(
                "could not connect; pair the badge from the computer's Bluetooth UI and "
                "enter the passkey shown on the badge"
            ) from error
        self.rx = self.client.services.get_characteristic(NUS_RX_UUID)
        tx = self.client.services.get_characteristic(NUS_TX_UUID)
        if self.rx is None or tx is None:
            await self.close()
            raise ConfigError("badge is missing the Nordic UART Service characteristics")
        await self.client.start_notify(tx, self._on_notify)

    def _on_notify(self, _characteristic: Any, data: bytearray) -> None:
        for raw in bytes(data).splitlines():
            try:
                message = json.loads(raw.decode("ascii"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                continue
            if isinstance(message, dict) and message.get("type") == "config_ack":
                self.ack = parse_config_ack(message)
                self.ack_event.set()
                return

    async def send_config(self, line: str) -> tuple[bool, str]:
        bridge = load_bridge_module()
        if self.client is None or not self.client.is_connected:
            await self.connect()
        mtu = int(getattr(self.client, "mtu_size", 23) or 23)
        chunk_size = max(20, min(244, mtu - 3))
        for chunk in bridge.chunk_line(line, chunk_size):
            await self.client.write_gatt_char(self.rx, chunk, response=False)
            await asyncio.sleep(0.02)
        try:
            await asyncio.wait_for(self.ack_event.wait(), timeout=CONFIG_TIMEOUT)
        except asyncio.TimeoutError as error:
            raise ConfigError("timed out waiting for config_ack") from error
        return self.ack if self.ack is not None else (False, "no acknowledgement")

    async def close(self) -> None:
        if self.client is not None:
            try:
                if self.client.is_connected:
                    await self.client.disconnect()
            except Exception:
                pass
            self.client = None


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Configure Wi-Fi and OpenCode settings on the OpenCode badge"
    )
    parser.add_argument("--wifi-ssid", default=None, help="2.4 GHz Wi-Fi SSID")
    parser.add_argument("--wifi-password", default=None, help="Wi-Fi password (empty for open)")
    parser.add_argument("--opencode-url", default=None, help="e.g. http://192.168.1.20:4096")
    parser.add_argument(
        "--opencode-password",
        default=None,
        help="OpenCode server password (default: OPENCODE_SERVER_PASSWORD)",
    )
    parser.add_argument("--interval", type=int, default=None, help="poll interval seconds (1-3600)")
    parser.add_argument("--clear-wifi", action="store_true", help="erase stored Wi-Fi credentials")
    parser.add_argument("--clear-opencode", action="store_true", help="erase stored OpenCode settings")
    parser.add_argument("--device-prefix", default=DEFAULT_DEVICE_PREFIX)
    parser.add_argument("--scan-timeout", type=float, default=DEFAULT_SCAN_TIMEOUT)
    parser.add_argument("--dry-run", action="store_true", help="print redacted config line only")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    if args.scan_timeout <= 0:
        print("error: --scan-timeout must be positive", file=sys.stderr)
        return 2
    wifi_password = args.wifi_password
    opencode_password = args.opencode_password
    if args.wifi_ssid and wifi_password is None:
        if sys.stdin.isatty():
            wifi_password = getpass.getpass("Wi-Fi password (empty for open network): ")
        else:
            wifi_password = ""
    if args.opencode_url and opencode_password is None:
        opencode_password = os.environ.get("OPENCODE_SERVER_PASSWORD")
        if opencode_password is None and sys.stdin.isatty():
            opencode_password = getpass.getpass("OpenCode password (empty for no auth): ")
        if opencode_password is None:
            opencode_password = ""
    try:
        line = build_config_line(
            wifi_ssid=args.wifi_ssid,
            wifi_password=wifi_password,
            opencode_url=args.opencode_url,
            opencode_password=opencode_password,
            interval=args.interval,
            clear_wifi=args.clear_wifi,
            clear_opencode=args.clear_opencode,
        )
    except ConfigError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2

    if args.dry_run:
        print(redact_config_line(line))
        return 0

    async def run() -> int:
        transport = ConfigBle(args.device_prefix, args.scan_timeout)
        try:
            await transport.connect()
            ok, error = await transport.send_config(line)
        except ConfigError as error:
            print(f"error: {error}", file=sys.stderr)
            return 1
        finally:
            await transport.close()
        if not ok:
            print(f"error: badge rejected config: {error}", file=sys.stderr)
            return 1
        print("Saved Wi-Fi/OpenCode settings to badge.")
        return 0

    return asyncio.run(run())


if __name__ == "__main__":
    raise SystemExit(main())
