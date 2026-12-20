#!/usr/bin/env python3
"""Server-side HTTP bridge from OpenCode v2 API to the badge/Android v1 endpoints.

The badge and Android bridge expect:
  GET /session
  GET /session/status
  GET /permission
  GET /question
  GET /session/<id>/message

OpenCode v2 exposes a different shape under /api. This bridge authenticates to
the local OpenCode v2 service with the service password and serves compact
v1-compatible JSON with HTTP Basic auth (username ``opencode``).
"""

from __future__ import annotations

import argparse
import base64
import json
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any

DEFAULT_UPSTREAM = "http://127.0.0.1:49374"
DEFAULT_SERVICE_JSON = "/root/.config/opencode/service.json"


def load_service_password(path: str) -> str:
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    password = data.get("password", "")
    if not password:
        raise RuntimeError(f"no password in {path}")
    return str(password)


def basic_header(password: str) -> str:
    token = base64.b64encode(f"opencode:{password}".encode("utf-8")).decode("ascii")
    return f"Basic {token}"


class Upstream:
    def __init__(self, base_url: str, password: str, timeout: float = 6.0) -> None:
        self.base = base_url.rstrip("/")
        self.password = password
        self.timeout = timeout
        self._info_lock = threading.Lock()
        self._version = ""
        self._version_time = 0.0

    def get(self, path: str) -> Any:
        req = urllib.request.Request(
            f"{self.base}{path}",
            headers={
                "Authorization": basic_header(self.password),
                "Accept": "application/json",
                "User-Agent": "ai-passport-v2-bridge/1.0",
            },
            method="GET",
        )
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                body = resp.read()
        except urllib.error.HTTPError as exc:
            raise RuntimeError(f"upstream HTTP {exc.code} for {path}") from exc
        except urllib.error.URLError as exc:
            raise RuntimeError(f"cannot reach upstream: {exc.reason}") from exc
        return json.loads(body.decode("utf-8"))

    def version(self) -> str:
        now = time.time()
        with self._info_lock:
            if self._version and now - self._version_time < 60:
                return self._version
        try:
            info = self.get("/api/info")
            version = str(info.get("version") or "")
        except Exception:
            version = ""
        with self._info_lock:
            self._version = version
            self._version_time = now
        return version

    def sessions(self) -> list[dict[str, Any]]:
        payload = self.get("/api/session")
        data = payload.get("data") if isinstance(payload, dict) else payload
        return [item for item in data if isinstance(item, dict)] if isinstance(data, list) else []

    def statuses(self) -> dict[str, Any]:
        payload = self.get("/api/session/active")
        data = payload.get("data") if isinstance(payload, dict) else {}
        out: dict[str, Any] = {}
        if isinstance(data, dict):
            for session_id, active in data.items():
                kind = active.get("type") if isinstance(active, dict) else active
                if kind in ("running", "busy"):
                    out[str(session_id)] = {"type": "busy"}
                elif kind in ("retry", "error"):
                    out[str(session_id)] = {"type": "retry"}
                else:
                    out[str(session_id)] = {"type": "idle"}
        return out

    def permissions(self) -> list[dict[str, Any]]:
        payload = self.get("/api/permission/request")
        data = payload.get("data") if isinstance(payload, dict) else payload
        out: list[dict[str, Any]] = []
        if not isinstance(data, list):
            return out
        for item in data:
            if not isinstance(item, dict):
                continue
            out.append({
                "id": item.get("id", ""),
                "sessionID": item.get("sessionID", item.get("sessionId", "")),
                "permission": item.get("action", item.get("permission", "permission")),
                "patterns": item.get("resources", item.get("patterns", [])),
                "message": item.get("message", ""),
            })
        return out

    def questions(self) -> list[dict[str, Any]]:
        sessions = self.sessions()
        try:
            active = set(self.statuses().keys())
        except Exception:
            active = set()
        ordered = sorted(
            sessions,
            key=lambda s: _timestamp_seconds((s.get("time") or {}).get("updated")) if isinstance(s.get("time"), dict) else 0.0,
            reverse=True,
        )
        candidates: list[str] = []
        for sid in list(active) + [str(s.get("id", "")) for s in ordered[:5]]:
            if sid.startswith("ses") and sid not in candidates:
                candidates.append(sid)
        out: list[dict[str, Any]] = []
        for sid in candidates[:6]:
            try:
                payload = self.get(f"/api/session/{urllib.parse.quote(sid, safe='')}/form")
            except Exception:
                continue
            data = payload.get("data") if isinstance(payload, dict) else payload
            if not isinstance(data, list):
                continue
            for form in data:
                if not isinstance(form, dict):
                    continue
                title = str(form.get("title") or "Question")
                out.append({
                    "id": form.get("id", f"form-{len(out)}"),
                    "sessionID": form.get("sessionID", sid),
                    "questions": [{"question": title, "header": title}],
                })
                if len(out) >= 10:
                    return out
        return out

    def messages(self, session_id: str) -> list[dict[str, Any]]:
        query = urllib.parse.urlencode({"limit": "30", "order": "desc"})
        payload = self.get(
            f"/api/session/{urllib.parse.quote(session_id, safe='')}/message?{query}"
        )
        data = payload.get("data") if isinstance(payload, dict) else payload
        messages = [m for m in data if isinstance(m, dict)] if isinstance(data, list) else []
        # Pick the newest assistant message and return a tiny v1-shaped record.
        latest: dict[str, Any] | None = None
        latest_ts = -1.0
        for message in messages:
            info = message.get("info") if isinstance(message.get("info"), dict) else message
            role = info.get("role") or info.get("type")
            if role != "assistant":
                continue
            ts = _timestamp_seconds(_time_value(info))
            if latest is None or ts >= latest_ts:
                latest = message
                latest_ts = ts
        if latest is None:
            return []
        info = latest.get("info") if isinstance(latest.get("info"), dict) else latest
        parts = latest.get("parts")
        if not isinstance(parts, list):
            parts = info.get("content") if isinstance(info.get("content"), list) else []
        tool = ""
        for part in parts:
            if not isinstance(part, dict):
                continue
            if part.get("type") in ("tool", "tool-invocation", "tool-call"):
                name = part.get("name") or part.get("tool") or part.get("toolName")
                if not name and isinstance(part.get("toolInvocation"), dict):
                    name = part["toolInvocation"].get("toolName")
                if name:
                    tool = str(name)
        model = info.get("model")
        if not isinstance(model, (dict, str)):
            model = info.get("modelID") or info.get("modelId") or ""
        time_obj = info.get("time") if isinstance(info.get("time"), dict) else {}
        created = time_obj.get("completed") or time_obj.get("created") or info.get("createdAt") or 0
        result_info = {
            "role": "assistant",
            "agent": info.get("agent") or info.get("mode") or "",
            "model": model,
            "time": {"created": created},
            "tokens": info.get("tokens") if isinstance(info.get("tokens"), dict) else {},
        }
        result_parts = [{"type": "tool", "name": tool}] if tool else []
        return [{"info": result_info, "parts": result_parts}]


def _timestamp_seconds(value: Any) -> float:
    try:
        number = float(value)
    except (TypeError, ValueError):
        return 0.0
    if number <= 0:
        return 0.0
    if number > 100_000_000_000:
        number /= 1000.0
    return number


def _time_value(info: dict[str, Any]) -> Any:
    time_obj = info.get("time") if isinstance(info.get("time"), dict) else {}
    return time_obj.get("completed") or time_obj.get("created") or info.get("createdAt") or info.get("created")


def session_to_v1(session: dict[str, Any], version: str) -> dict[str, Any]:
    time_obj = session.get("time") if isinstance(session.get("time"), dict) else {}
    updated = time_obj.get("updated") or time_obj.get("created") or time_obj.get("busy") or time_obj.get("idle") or 0
    return {
        "id": session.get("id", ""),
        "title": session.get("title") or session.get("slug") or session.get("id", ""),
        "version": session.get("version") or version,
        "time": {"created": time_obj.get("created", 0), "updated": updated},
        "agent": session.get("agent", ""),
        "model": session.get("model") if isinstance(session.get("model"), (dict, str)) else "",
        "tokens": session.get("tokens") if isinstance(session.get("tokens"), dict) else {},
    }


class Handler(BaseHTTPRequestHandler):
    upstream: Upstream
    password: str
    server_version = "ai-passport-v2-bridge/1.0"

    def log_message(self, fmt: str, *args: Any) -> None:
        sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))

    def _send_json(self, status: int, payload: Any) -> None:
        body = json.dumps(payload, separators=(",", ":"), ensure_ascii=True).encode("ascii")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _authorized(self) -> bool:
        if not self.password:
            return True
        header = self.headers.get("Authorization", "")
        expected = basic_header(self.password)
        return header == expected

    def do_GET(self) -> None:  # noqa: N802
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path.rstrip("/") or "/"
        if path in ("/", "/health"):
            self._send_json(200, {"ok": True, "service": "ai-passport-v2-bridge"})
            return
        if not self._authorized():
            self.send_response(401)
            self.send_header("WWW-Authenticate", 'Basic realm="opencode"')
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        try:
            if path == "/session":
                version = self.upstream.version()
                self._send_json(200, [session_to_v1(s, version) for s in self.upstream.sessions()])
            elif path == "/session/status":
                self._send_json(200, self.upstream.statuses())
            elif path == "/permission":
                self._send_json(200, self.upstream.permissions())
            elif path == "/question":
                self._send_json(200, self.upstream.questions())
            elif path.startswith("/session/") and path.endswith("/message"):
                session_id = urllib.parse.unquote(path[len("/session/"):-len("/message")])
                if not session_id.startswith("ses"):
                    self._send_json(400, {"error": "bad session id"})
                    return
                self._send_json(200, self.upstream.messages(session_id))
            elif path == "/api/info":
                self._send_json(200, {"version": self.upstream.version()})
            else:
                self._send_json(404, {"error": "not found"})
        except Exception as exc:
            self._send_json(502, {"error": str(exc)})


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="OpenCode v2 to badge v1 HTTP bridge")
    parser.add_argument("--listen", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=4096)
    parser.add_argument("--upstream", default=DEFAULT_UPSTREAM)
    parser.add_argument("--service-json", default=DEFAULT_SERVICE_JSON)
    parser.add_argument("--password", default="", help="HTTP Basic password for clients (user opencode)")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        upstream_password = load_service_password(args.service_json)
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    Handler.upstream = Upstream(args.upstream, upstream_password)
    Handler.password = args.password
    httpd = ThreadingHTTPServer((args.listen, args.port), Handler)
    print(f"listening on http://{args.listen}:{args.port} -> {args.upstream}", flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
