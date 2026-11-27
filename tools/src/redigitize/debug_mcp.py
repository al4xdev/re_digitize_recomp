"""MCP server (stdio JSON-RPC 2.0) for the PortableKit debug socket."""
from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import time
from pathlib import Path

from . import layout as L

_PROC: subprocess.Popen | None = None
_SOCK: socket.socket | None = None
_SOCK_PATH = f"/tmp/redigitize_debug_{os.getpid()}.sock"


def _connect() -> socket.socket:
    global _SOCK
    if _SOCK is not None:
        return _SOCK
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(10.0)
    s.connect(_SOCK_PATH)
    _SOCK = s
    return s


def _send(cmd: str) -> str:
    global _SOCK
    s = _connect()
    try:
        s.sendall((cmd + "\n").encode("utf-8"))
        buf = bytearray()
        while not buf.endswith(b"\n"):
            chunk = s.recv(4096)
            if not chunk:
                raise ConnectionError("debug socket closed")
            buf.extend(chunk)
        return buf.decode("utf-8").rstrip("\r\n")
    except OSError:
        _SOCK = None
        raise


def _launch(args: dict) -> str:
    global _PROC, _SOCK, _SOCK_PATH
    if _PROC is not None and _PROC.poll() is None:
        return "already running"
    if _SOCK is not None:
        _SOCK.close()
        _SOCK = None
    sock_path = args.get("socket_path") or _SOCK_PATH
    _SOCK_PATH = sock_path
    env = os.environ.copy()
    env["REDIGITIZE_DEBUG_SOCKET"] = sock_path
    if args.get("paused", True):
        env["REDIGITIZE_DEBUG_PAUSE"] = "1"
    if args.get("data_dir"):
        env["REDIGITIZE_DATA_DIR"] = str(args["data_dir"])
    if args.get("no_render"):
        env["REDIGITIZE_NO_RENDER"] = "1"
    if args.get("no_audio", True):
        env["REDIGITIZE_NO_AUDIO"] = "1"
    if args.get("no_interpreter", True):
        env["PSPRECOMP_NO_INTERPRETER"] = "1"
    _PROC = subprocess.Popen(
        [str(L.BUILD_BIN)],
        cwd=str(L.REPO_ROOT),
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    for _ in range(100):
        if Path(sock_path).exists():
            try:
                return _send("STATUS")
            except OSError:
                pass
        if _PROC.poll() is not None:
            raise RuntimeError(f"process exited early with code {_PROC.returncode}")
        time.sleep(0.05)
    raise TimeoutError("timed out waiting for debug socket")


TOOLS = [
    {"name": "debug_launch", "description": "Launch ReDigitizeNative with debug socket.",
     "inputSchema": {"type": "object", "properties": {
         "data_dir": {"type": "string"}, "paused": {"type": "boolean"},
         "no_render": {"type": "boolean"}, "no_audio": {"type": "boolean"}}}},
    {"name": "debug_status", "description": "Return frame count, paused state, time_us, pc.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "debug_pause", "description": "Pause execution at the next frame boundary.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "debug_resume", "description": "Resume execution.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "debug_step", "description": "Advance N frames and re-pause.",
     "inputSchema": {"type": "object", "properties": {"frames": {"type": "integer", "minimum": 1}}}},
    {"name": "debug_peek", "description": "Read guest memory bytes as hex.",
     "inputSchema": {"type": "object", "required": ["address", "length"],
                     "properties": {"address": {"type": "string"}, "length": {"type": "integer"}}}},
    {"name": "debug_poke", "description": "Write hex bytes to guest memory.",
     "inputSchema": {"type": "object", "required": ["address", "hex"],
                     "properties": {"address": {"type": "string"}, "hex": {"type": "string"}}}},
    {"name": "debug_pad", "description": "Enqueue an input_script step (e.g. '0:pad a 2').",
     "inputSchema": {"type": "object", "required": ["step"],
                     "properties": {"step": {"type": "string"}}}},
    {"name": "debug_shot", "description": "Capture current frame to a BMP path.",
     "inputSchema": {"type": "object", "required": ["path"],
                     "properties": {"path": {"type": "string"}}}},
    {"name": "debug_quit", "description": "Stop the running game cleanly.",
     "inputSchema": {"type": "object", "properties": {}}},
]


def _call_tool(name: str, args: dict) -> str:
    if name == "debug_launch":
        return _launch(args)
    if name == "debug_status":
        return _send("STATUS")
    if name == "debug_pause":
        return _send("PAUSE")
    if name == "debug_resume":
        return _send("RESUME")
    if name == "debug_step":
        return _send(f"STEP {int(args.get('frames', 1))}")
    if name == "debug_peek":
        return _send(f"PEEK {args['address']} {int(args['length'])}")
    if name == "debug_poke":
        return _send(f"POKE {args['address']} {args['hex']}")
    if name == "debug_pad":
        return _send(f"PAD {args['step']}")
    if name == "debug_shot":
        return _send(f"SHOT {args['path']}")
    if name == "debug_quit":
        res = _send("QUIT")
        if _PROC is not None:
            _PROC.wait(timeout=5)
        return res
    raise ValueError(f"unknown tool: {name}")


def main() -> int:
    for raw in sys.stdin:
        raw = raw.strip()
        if not raw:
            continue
        req = json.loads(raw)
        req_id = req.get("id")
        method = req.get("method")
        params = req.get("params") or {}
        if method == "initialize":
            result = {
                "protocolVersion": "2024-11-05",
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "redigitize-debug", "version": "0.1.0"},
            }
        elif method == "notifications/initialized":
            continue
        elif method == "tools/list":
            result = {"tools": TOOLS}
        elif method == "tools/call":
            try:
                text = _call_tool(params["name"], params.get("arguments") or {})
                result = {"content": [{"type": "text", "text": text}]}
            except Exception as exc:
                result = {"content": [{"type": "text", "text": f"error: {exc}"}], "isError": True}
        else:
            if req_id is None:
                continue
            sys.stdout.write(json.dumps({"jsonrpc": "2.0", "id": req_id,
                                         "error": {"code": -32601, "message": "method not found"}}) + "\n")
            sys.stdout.flush()
            continue
        if req_id is not None:
            sys.stdout.write(json.dumps({"jsonrpc": "2.0", "id": req_id, "result": result}) + "\n")
            sys.stdout.flush()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
