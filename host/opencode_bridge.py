#!/usr/bin/env python3
"""Read-only OpenCode host bridge for the FoloToy AI Passport badge.

The bridge polls a local OpenCode server with HTTP Basic auth (username
``opencode``, password from ``OPENCODE_SERVER_PASSWORD``), builds compact
newline-delimited snapshot lines, and optionally sends them to the badge over
BLE Nordic UART Service using ``bleak``. It never approves permissions or
answers questions; the badge only displays state.

Examples:
    OPENCODE_SERVER_PASSWORD=secret python3 host/opencode_bridge.py --dry-run --once
    OPENCODE_SERVER_PASSWORD=secret python3 host/opencode_bridge.py --once
    OPENCODE_SERVER_PASSWORD=secret python3 host/opencode_bridge.py
"""

from __future__ import annotations

import argparse
import asyncio
import base64
import json
import os
import socket
import sys
import time
import urllib.error
import urllib.request
from typing import Any, Iterable

PROTOCOL_VERSION = 1
DEFAULT_URL = "http://127.0.0.1:4096"
DEFAULT_DEVICE_PREFIX = "OpenCode-"
DEFAULT_INTERVAL = 2.0
DEFAULT_SNIFF_TIMEOUT = 8.0
MAX_LINE_BYTES = 3072

# Mirror the fixed capacities in main/badge_types.h; the C buffers include NUL.
LIMITS = {
    "id": 27,
    "session_title": 39,
    "agent": 15,
    "model": 23,
    "tool": 15,
    "prompt_title": 47,
    "host": 23,
    "oc_version": 15,
}

NUS_SERVICE_UUID = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
NUS_RX_UUID = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
NUS_TX_UUID = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"

OVERALL_OFFLINE = 0
OVERALL_IDLE = 1
OVERALL_WORKING = 2
OVERALL_WAITING = 3

SESSION_IDLE = 0
SESSION_BUSY = 1
SESSION_RETRY = 2

PROMPT_PERMISSION = 0
PROMPT_QUESTION = 1

# Blessing of keeping request failures testable without leaking the password.
class BridgeError(RuntimeError):
    pass


def sanitize(value: Any, max_length: int) -> str:
    """Reduce text to printable ASCII and bound it to max_length characters."""
    if value is None:
        return ""
    chars: list[str] = []
    for ch in str(value):
        code = ord(ch)
        if ch in "\n\r\t":
            chars.append(" ")
        elif 0x20 <= code <= 0x7E:
            chars.append(ch)
        else:
            chars.append("?")
    return "".join(chars).strip()[:max_length]


def auth_header(password: str) -> str:
    token = base64.b64encode(f"opencode:{password}".encode("utf-8")).decode("ascii")
    return f"Basic {token}"


def format_age(age_s: int) -> str:
    if age_s < 0:
        age_s = 0
    if age_s < 60:
        return f"{age_s}s"
    if age_s < 3600:
        return f"{age_s // 60}m"
    if age_s < 86400:
        return f"{age_s // 3600}h"
    return f"{age_s // 86400}d"


def _timestamp_seconds(value: Any) -> float | None:
    try:
        number = float(value)
    except (TypeError, ValueError):
        return None
    if number <= 0:
        return None
    # OpenCode timestamps are usually epoch milliseconds.
    if number > 100_000_000_000:
        return number / 1000.0
    return number


def _token_count(tokens: Any) -> int:
    if not isinstance(tokens, dict):
        return 0
    total = 0
    for key in ("input", "output", "reasoning"):
        try:
            value = tokens.get(key, 0)
            if isinstance(value, (int, float)) and value > 0:
                total += int(value)
        except (TypeError, ValueError):
            pass
    return total


def _model_name(info: dict[str, Any]) -> str:
    model = info.get("model") if isinstance(info, dict) else None
    if isinstance(model, dict):
        name = model.get("id") or model.get("modelID") or model.get("name") or ""
        return str(name)
    if isinstance(model, str) and model:
        return model
    if isinstance(info, dict):
        for key in ("modelID", "modelId"):
            if info.get(key):
                return str(info[key])
    return ""


def _iter_messages(payload: Any) -> Iterable[tuple[dict[str, Any], list[Any]]]:
    if isinstance(payload, dict):
        payload = payload.get("data", payload.get("messages", []))
    if not isinstance(payload, list):
        return
    for item in payload:
        if not isinstance(item, dict):
            continue
        info = item.get("info") if isinstance(item.get("info"), dict) else item
        parts = item.get("parts")
        if parts is None and isinstance(info.get("content"), list):
            parts = info.get("content")
        if not isinstance(parts, list):
            parts = []
        yield info, parts


def session_detail(messages_payload: Any, session: dict[str, Any]) -> dict[str, Any]:
    """Extract latest assistant metadata from a session messages payload."""
    latest_assistant: dict[str, Any] | None = None
    latest_time = -1.0
    latest_tool = ""
    for info, parts in _iter_messages(messages_payload):
        role = info.get("role") or info.get("type")
        message_type = info.get("type")
        is_assistant = role == "assistant" or message_type == "assistant" or (
            "role" not in info and "type" not in info and isinstance(info.get("model"), dict)
        )
        if not is_assistant:
            continue
        time_info = info.get("time") if isinstance(info.get("time"), dict) else {}
        created = _timestamp_seconds(
            time_info.get("completed")
            or time_info.get("created")
            or info.get("createdAt")
            or info.get("created")
        ) or 0.0
        if latest_assistant is None or created >= latest_time:
            latest_time = created
            latest_assistant = info
            tool = ""
            for part in parts:
                if not isinstance(part, dict):
                    continue
                part_type = part.get("type")
                if part_type in ("tool", "tool-invocation", "tool-call"):
                    name = part.get("name") or part.get("tool") or part.get("toolName")
                    if not name and isinstance(part.get("toolInvocation"), dict):
                        name = part["toolInvocation"].get("toolName")
                    if name:
                        tool = str(name)
            latest_tool = tool

    agent = ""
    model = ""
    tool = latest_tool
    tokens = 0
    if latest_assistant is not None:
        agent = str(latest_assistant.get("agent") or latest_assistant.get("mode") or "")
        model = _model_name(latest_assistant)
        tokens = _token_count(latest_assistant.get("tokens"))
    if not agent:
        agent = str(session.get("agent") or "")
    if not model:
        model = _model_name(session)
    if tokens == 0:
        tokens = _token_count(session.get("tokens"))
    return {"agent": agent, "model": model, "tool": tool, "tokens": tokens}


def _status_code(value: Any) -> int:
    status_type = value.get("type") if isinstance(value, dict) else value
    if status_type == "busy":
        return SESSION_BUSY
    if status_type == "retry":
        return SESSION_RETRY
    return SESSION_IDLE


def build_snapshot(
    sessions: Any,
    statuses: Any,
    permissions: Any,
    questions: Any,
    messages_by_session: dict[str, Any] | None = None,
    *,
    seq: int,
    now: float | None = None,
    host: str | None = None,
    oc_version: str = "",
) -> dict[str, Any]:
    """Build the snapshot dict the badge expects from OpenCode API payloads."""
    now = time.time() if now is None else now
    messages_by_session = messages_by_session or {}
    session_list = [item for item in sessions if isinstance(item, dict)] if isinstance(sessions, list) else []
    status_map = statuses if isinstance(statuses, dict) else {}
    permission_list = permissions if isinstance(permissions, list) else []
    question_list = questions if isinstance(questions, list) else []

    busy_count = 0
    for session in session_list:
        session_id = str(session.get("id", ""))
        if _status_code(status_map.get(session_id)) in (SESSION_BUSY, SESSION_RETRY):
            busy_count += 1
    idle_count = max(0, len(session_list) - busy_count)

    def sort_key(session: dict[str, Any]) -> float:
        time_info = session.get("time") if isinstance(session.get("time"), dict) else {}
        updated = _timestamp_seconds(time_info.get("updated") or time_info.get("created"))
        return updated or 0.0

    ordered = sorted(session_list, key=sort_key, reverse=True)[:3]

    session_entries: list[dict[str, Any]] = []
    per_session_tokens: dict[str, int] = {}
    for session in session_list:
        session_id = str(session.get("id", ""))
        detail = session_detail(messages_by_session.get(session_id), session)
        per_session_tokens[session_id] = detail["tokens"]

    for session in ordered:
        session_id = str(session.get("id", ""))
        detail = session_detail(messages_by_session.get(session_id), session)
        time_info = session.get("time") if isinstance(session.get("time"), dict) else {}
        updated_s = _timestamp_seconds(time_info.get("updated") or time_info.get("created"))
        age_s = max(0, int(now - updated_s)) if updated_s is not None else 0
        state = _status_code(status_map.get(session_id))
        title = session.get("title") or session.get("slug") or session_id
        session_entries.append(
            {
                "id": sanitize(session_id, LIMITS["id"]),
                "title": sanitize(title, LIMITS["session_title"]),
                "agent": sanitize(detail["agent"], LIMITS["agent"]),
                "model": sanitize(detail["model"], LIMITS["model"]),
                "tool": sanitize(detail["tool"], LIMITS["tool"]),
                "tokens": int(detail["tokens"]),
                "updated": int(updated_s) if updated_s is not None else 0,
                "age": age_s,
                "state": state,
            }
        )

    prompts: list[dict[str, Any]] = []
    for permission in permission_list:
        if not isinstance(permission, dict) or len(prompts) >= 3:
            continue
        patterns = permission.get("patterns") if isinstance(permission.get("patterns"), list) else []
        permission_name = permission.get("permission") or "permission"
        first_pattern = patterns[0] if patterns else ""
        title = f"{permission_name} {first_pattern}".strip()
        prompts.append(
            {
                "id": sanitize(permission.get("id") or f"per{len(prompts)}", LIMITS["id"]),
                "session_id": sanitize(permission.get("sessionID") or "", LIMITS["id"]),
                "title": sanitize(title or "Permission request", LIMITS["prompt_title"]),
                "kind": PROMPT_PERMISSION,
            }
        )
    for question in question_list:
        if not isinstance(question, dict) or len(prompts) >= 3:
            continue
        questions_list = question.get("questions") if isinstance(question.get("questions"), list) else []
        first = questions_list[0] if questions_list and isinstance(questions_list[0], dict) else {}
        title = first.get("question") or first.get("header") or "Question"
        prompts.append(
            {
                "id": sanitize(question.get("id") or f"que{len(prompts)}", LIMITS["id"]),
                "session_id": sanitize(question.get("sessionID") or "", LIMITS["id"]),
                "title": sanitize(title, LIMITS["prompt_title"]),
                "kind": PROMPT_QUESTION,
            }
        )

    if prompts:
        overall = OVERALL_WAITING
    elif busy_count > 0:
        overall = OVERALL_WORKING
    else:
        overall = OVERALL_IDLE

    total_tokens = sum(per_session_tokens.values())
    version = oc_version
    if not version:
        for session in ordered:
            if session.get("version"):
                version = str(session["version"])
                break

    snapshot = {
        "type": "snapshot",
        "v": PROTOCOL_VERSION,
        "seq": int(seq) & 0xFFFFFFFF,
        "host": sanitize(host if host is not None else socket.gethostname(), LIMITS["host"]),
        "oc": sanitize(version, LIMITS["oc_version"]),
        "time": int(now),
        "overall": overall,
        "busy": busy_count,
        "idle": idle_count,
        "total": len(session_list),
        "tokens": int(total_tokens),
        "sessions": session_entries,
        "prompts": prompts,
    }
    return snapshot


def encode_snapshot(snapshot: dict[str, Any]) -> str:
    line = json.dumps(snapshot, separators=(",", ":"), ensure_ascii=True)
    encoded = line.encode("ascii")
    if len(encoded) + 1 > MAX_LINE_BYTES:
        raise BridgeError(f"snapshot line is {len(encoded) + 1} bytes, limit {MAX_LINE_BYTES}")
    return line


def chunk_line(line: str, chunk_size: int) -> list[bytes]:
    if chunk_size <= 0:
        raise ValueError("chunk_size must be positive")
    data = (line + "\n").encode("ascii")
    return [data[index : index + chunk_size] for index in range(0, len(data), chunk_size)]


class BridgeClient:
    """Small stdlib HTTP client for the OpenCode server API."""

    def __init__(
        self,
        base_url: str = DEFAULT_URL,
        password: str | None = None,
        timeout: float = 5.0,
        seq_start: int = 1,
    ) -> None:
        self.base_url = base_url.rstrip("/")
        if password is None:
            password = os.environ.get("OPENCODE_SERVER_PASSWORD")
        if not password:
            raise BridgeError(
                "OPENCODE_SERVER_PASSWORD is not set; export the OpenCode server password"
            )
        self._authorization = auth_header(password)
        self.timeout = timeout
        self.seq = seq_start

    def _get(self, path: str) -> Any:
        request = urllib.request.Request(
            f"{self.base_url}{path}",
            headers={
                "Authorization": self._authorization,
                "Accept": "application/json",
                "User-Agent": "opencode-badge-bridge/1.0",
            },
            method="GET",
        )
        try:
            with urllib.request.urlopen(request, timeout=self.timeout) as response:
                body = response.read()
        except urllib.error.HTTPError as error:
            if error.code == 401:
                raise BridgeError(
                    "OpenCode server rejected authentication (expected Basic user 'opencode' "
                    "and OPENCODE_SERVER_PASSWORD)"
                ) from error
            raise BridgeError(f"GET {path} failed with HTTP {error.code}") from error
        except urllib.error.URLError as error:
            raise BridgeError(f"cannot reach OpenCode server at {self.base_url}: {error.reason}") from error
        try:
            return json.loads(body.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            raise BridgeError(f"GET {path} returned invalid JSON") from error

    def _get_optional(self, path: str, default: Any) -> Any:
        try:
            return self._get(path)
        except BridgeError:
            return default

    def collect(self, host: str | None = None) -> dict[str, Any]:
        sessions = self._get("/session")
        if not isinstance(sessions, list):
            raise BridgeError("/session response is not a JSON array")
        statuses = self._get_optional("/session/status", {})
        permissions = self._get_optional("/permission", [])
        questions = self._get_optional("/question", [])

        ordered = sorted(
            [item for item in sessions if isinstance(item, dict)],
            key=lambda item: _timestamp_seconds(
                (item.get("time") or {}).get("updated") if isinstance(item.get("time"), dict) else None
            )
            or 0.0,
            reverse=True,
        )[:3]
        messages_by_session: dict[str, Any] = {}
        for session in ordered:
            session_id = session.get("id")
            if not isinstance(session_id, str) or not session_id:
                continue
            try:
                messages_by_session[session_id] = self._get(f"/session/{session_id}/message")
            except BridgeError:
                messages_by_session[session_id] = []

        snapshot = build_snapshot(
            sessions,
            statuses,
            permissions,
            questions,
            messages_by_session,
            seq=self.seq,
            now=time.time(),
            host=host,
        )
        self.seq = (self.seq + 1) & 0xFFFFFFFF
        if self.seq == 0:
            self.seq = 1
        return snapshot

    def next_line(self, host: str | None = None) -> str:
        return encode_snapshot(self.collect(host=host))


class BleTransport:
    """Minimal bleak wrapper for the badge's NUS RX/TX characteristics."""

    def __init__(self, device_prefix: str, scan_timeout: float, host: str | None = None) -> None:
        try:
            import bleak  # noqa: F401
        except ImportError as error:
            raise BridgeError(
                "bleak is required for BLE output; install with: python3 -m pip install bleak"
            ) from error
        self.device_prefix = device_prefix
        self.scan_timeout = scan_timeout
        self.host = host
        self.client: Any = None
        self.rx: Any = None
        self.refresh_event = asyncio.Event()
        self.acked_seq: int | None = None

    async def connect(self) -> None:
        from bleak import BleakClient, BleakScanner

        devices = await BleakScanner.discover(timeout=self.scan_timeout)
        target = None
        for device in devices:
            name = device.name or ""
            if name.startswith(self.device_prefix):
                target = device
                break
        if target is None:
            raise BridgeError(
                f"no BLE device named {self.device_prefix}* found; keep the badge powered "
                "and pair it from the host"
            )
        self.client = BleakClient(target.address, timeout=self.scan_timeout)
        await self.client.connect()
        self.rx = self.client.services.get_characteristic(NUS_RX_UUID)
        tx = self.client.services.get_characteristic(NUS_TX_UUID)
        if self.rx is None or tx is None:
            await self.client.disconnect()
            self.client = None
            raise BridgeError("badge is missing the Nordic UART Service characteristics")
        try:
            await self.client.start_notify(tx, self._on_notify)
        except Exception:
            # TX may be notify-only after encryption; failure here should not
            # prevent sending snapshots, but log for the operator.
            print("warning: could not subscribe to badge TX notifications", file=sys.stderr)

    def _on_notify(self, _characteristic: Any, data: bytearray) -> None:
        for raw in bytes(data).splitlines():
            try:
                message = json.loads(raw.decode("ascii"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                continue
            if not isinstance(message, dict):
                continue
            if message.get("type") == "refresh":
                self.refresh_event.set()
            elif message.get("type") == "ack" and isinstance(message.get("seq"), int):
                self.acked_seq = message["seq"]

    async def send_line(self, line: str) -> None:
        if self.client is None or not self.client.is_connected:
            await self.connect()
        mtu = int(getattr(self.client, "mtu_size", 23) or 23)
        chunk_size = max(20, min(244, mtu - 3))
        for chunk in chunk_line(line, chunk_size):
            await self.client.write_gatt_char(self.rx, chunk, response=False)
            await asyncio.sleep(0.008)

    async def close(self) -> None:
        if self.client is not None:
            try:
                if self.client.is_connected:
                    await self.client.disconnect()
            except Exception:
                pass
            self.client = None


async def run_bridge(args: argparse.Namespace, client: BridgeClient) -> int:
    if args.dry_run:
        iterations = 1 if args.once else -1
        count = 0
        while iterations < 0 or count < iterations:
            try:
                line = await asyncio.to_thread(client.next_line, args.host)
            except BridgeError as error:
                print(f"error: {error}", file=sys.stderr)
                if args.once:
                    return 1
                await asyncio.sleep(args.interval)
                continue
            print(line, flush=True)
            count += 1
            if iterations < 0:
                await asyncio.sleep(args.interval)
        return 0

    transport = BleTransport(args.device_prefix, args.scan_timeout, host=args.host)
    try:
        while True:
            try:
                await transport.send_line(await asyncio.to_thread(client.next_line, args.host))
                if args.once:
                    return 0
            except BridgeError as error:
                print(f"error: {error}", file=sys.stderr)
                if args.once:
                    return 1
                await transport.close()
                await asyncio.sleep(args.interval)
                continue
            except Exception as error:  # bleak connection/write failures
                print(f"BLE error: {error}", file=sys.stderr)
                if args.once:
                    return 1
                await transport.close()
                await asyncio.sleep(args.interval)
                continue
            try:
                await asyncio.wait_for(transport.refresh_event.wait(), timeout=args.interval)
            except asyncio.TimeoutError:
                pass
            transport.refresh_event.clear()
    finally:
        await transport.close()


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="OpenCode host bridge for the AI Passport badge")
    parser.add_argument("--url", default=os.environ.get("OPENCODE_URL", DEFAULT_URL),
                        help=f"OpenCode server URL (default: {DEFAULT_URL})")
    parser.add_argument("--password", default=None,
                        help="server password (default: OPENCODE_SERVER_PASSWORD)")
    parser.add_argument("--host", default=None,
                        help="host label shown on the badge (default: this computer's hostname)")
    parser.add_argument("--interval", type=float, default=DEFAULT_INTERVAL,
                        help=f"snapshot interval in seconds (default: {DEFAULT_INTERVAL})")
    parser.add_argument("--dry-run", action="store_true",
                        help="print snapshot JSON lines instead of sending over BLE")
    parser.add_argument("--once", action="store_true",
                        help="send or print one snapshot and exit")
    parser.add_argument("--device-prefix", default=DEFAULT_DEVICE_PREFIX,
                        help=f"BLE device name prefix (default: {DEFAULT_DEVICE_PREFIX})")
    parser.add_argument("--scan-timeout", type=float, default=DEFAULT_SNIFF_TIMEOUT,
                        help=f"BLE scan timeout in seconds (default: {DEFAULT_SNIFF_TIMEOUT})")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    if args.interval <= 0:
        print("error: --interval must be positive", file=sys.stderr)
        return 2
    if args.scan_timeout <= 0:
        print("error: --scan-timeout must be positive", file=sys.stderr)
        return 2
    try:
        client = BridgeClient(base_url=args.url, password=args.password)
    except BridgeError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    try:
        return asyncio.run(run_bridge(args, client))
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
