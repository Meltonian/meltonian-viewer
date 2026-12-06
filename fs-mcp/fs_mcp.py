#!/usr/bin/env python3
"""
fs-mcp: MCP (stdio) bridge to the Firestorm / Second Life viewer's
external-editor JSON-RPC WebSocket server.

    Claude  <-stdio MCP->  fs_mcp.py  <-ws://127.0.0.1:9020->  viewer

Zero third-party dependencies (Python 3.10+ standard library only), so it
runs on whatever Python is installed.

The viewer side is documented in phoenix-firestorm/doc/external-editor-json-rpc.md.
Connection flow: TCP -> WebSocket upgrade (no Origin header) -> viewer calls
session.handshake -> we answer with the UUID read from the challenge file ->
viewer sends session.ok -> calls allowed.
"""

from __future__ import annotations

import base64
import collections
import hashlib
import json
import os
import socket
import struct
import sys
import threading
import time
import traceback

SERVER_NAME = "fs-mcp"
SERVER_VERSION = "0.3.0"
DEFAULT_HOST = os.environ.get("FS_MCP_HOST", "127.0.0.1")
DEFAULT_PORT = int(os.environ.get("FS_MCP_PORT", "9020"))
LOG_PATH = os.environ.get("FS_MCP_LOG", os.path.join(os.path.dirname(os.path.abspath(__file__)), "fs_mcp.log"))
EVENT_BUFFER = 500
CHAT_BUFFER = 1000


# ----------------------------------------------------------------------------
# logging (never to stdout: stdout is the MCP channel)
# ----------------------------------------------------------------------------
_log_lock = threading.Lock()


def log(*parts):
    line = time.strftime("%Y-%m-%d %H:%M:%S ") + " ".join(str(p) for p in parts)
    with _log_lock:
        try:
            with open(LOG_PATH, "a", encoding="utf-8") as fh:
                fh.write(line + "\n")
        except OSError:
            pass
        print(line, file=sys.stderr, flush=True)


# ----------------------------------------------------------------------------
# minimal RFC 6455 WebSocket client
# ----------------------------------------------------------------------------
class WSClosed(Exception):
    pass


class WebSocket:
    GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

    def __init__(self, host: str, port: int, timeout: float = 5.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(None)
        self._send_lock = threading.Lock()
        self._handshake(host, port)

    def _handshake(self, host, port):
        key = base64.b64encode(os.urandom(16)).decode()
        req = (
            f"GET / HTTP/1.1\r\n"
            f"Host: {host}:{port}\r\n"
            f"Upgrade: websocket\r\n"
            f"Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\n"
            f"Sec-WebSocket-Version: 13\r\n"
            f"\r\n"  # deliberately no Origin header: the viewer refuses browsers
        )
        self.sock.sendall(req.encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("viewer closed the connection during WebSocket upgrade")
            buf += chunk
        head, self._pending = buf.split(b"\r\n\r\n", 1)
        lines = head.decode(errors="replace").split("\r\n")
        if " 101 " not in lines[0] + " ":
            raise ConnectionError(f"WebSocket upgrade refused: {lines[0]}")
        headers = {}
        for ln in lines[1:]:
            if ":" in ln:
                k, v = ln.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        expect = base64.b64encode(hashlib.sha1((key + self.GUID).encode()).digest()).decode()
        if headers.get("sec-websocket-accept") != expect:
            raise ConnectionError("bad Sec-WebSocket-Accept from viewer")

    def _recv_exact(self, n: int) -> bytes:
        out = b""
        if self._pending:
            out, self._pending = self._pending[:n], self._pending[n:]
        while len(out) < n:
            chunk = self.sock.recv(n - len(out))
            if not chunk:
                raise WSClosed("socket closed")
            out += chunk
        return out

    def _send_frame(self, opcode: int, payload: bytes):
        header = bytes([0x80 | opcode])
        n = len(payload)
        if n < 126:
            header += bytes([0x80 | n])
        elif n < 65536:
            header += bytes([0x80 | 126]) + struct.pack("!H", n)
        else:
            header += bytes([0x80 | 127]) + struct.pack("!Q", n)
        mask = os.urandom(4)
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        with self._send_lock:
            self.sock.sendall(header + mask + masked)

    def send_text(self, text: str):
        self._send_frame(0x1, text.encode("utf-8"))

    def recv_text(self) -> str:
        """Return the next complete text message; handles ping/close/fragments."""
        parts: list[bytes] = []
        while True:
            b0, b1 = self._recv_exact(2)
            fin, opcode = b0 & 0x80, b0 & 0x0F
            n = b1 & 0x7F
            if n == 126:
                n = struct.unpack("!H", self._recv_exact(2))[0]
            elif n == 127:
                n = struct.unpack("!Q", self._recv_exact(8))[0]
            mask = self._recv_exact(4) if b1 & 0x80 else None
            data = self._recv_exact(n) if n else b""
            if mask:
                data = bytes(b ^ mask[i % 4] for i, b in enumerate(data))
            if opcode == 0x8:  # close
                try:
                    self._send_frame(0x8, data[:2])
                except OSError:
                    pass
                raise WSClosed(data[2:].decode(errors="replace") or "closed by viewer")
            if opcode == 0x9:  # ping
                self._send_frame(0xA, data)
                continue
            if opcode == 0xA:  # pong
                continue
            parts.append(data)
            if fin:
                return b"".join(parts).decode("utf-8", errors="replace")

    def close(self):
        try:
            self._send_frame(0x8, struct.pack("!H", 1000))
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


# ----------------------------------------------------------------------------
# JSON-RPC session with the viewer
# ----------------------------------------------------------------------------
class RPCError(Exception):
    def __init__(self, code, message, data=None):
        super().__init__(f"{code}: {message}")
        self.code, self.message, self.data = code, message, data


class ViewerSession:
    def __init__(self, host=DEFAULT_HOST, port=DEFAULT_PORT):
        self.host, self.port = host, port
        self.ws: WebSocket | None = None
        self.lock = threading.Lock()  # guards connect/disconnect
        self.ready = threading.Event()
        self.handshake: dict = {}
        self.auth_error: str | None = None
        self._next_id = 1
        self._pending: dict = {}
        self._pending_lock = threading.Lock()
        self.events = collections.deque(maxlen=EVENT_BUFFER)
        self.events_lock = threading.Lock()
        self.event_seq = 0
        self.published: dict = {}  # object_id -> PublishedObject (merged)
        self.publish_cv = threading.Condition()
        self.chat = collections.deque(maxlen=CHAT_BUFFER)  # meltonian.chat lines, viewer seq numbers
        self.chat_cv = threading.Condition()

    # -- connection -----------------------------------------------------------
    def connected(self) -> bool:
        return self.ws is not None and self.ready.is_set()

    def ensure(self, timeout=35.0):
        with self.lock:
            if self.connected():
                return
            self._disconnect_locked()
            self.ready.clear()
            self.auth_error = None
            try:
                self.ws = WebSocket(self.host, self.port)
            except (ConnectionRefusedError, socket.timeout, OSError) as exc:
                self.ws = None
                raise RPCError(
                    -32000,
                    f"Cannot reach the viewer at ws://{self.host}:{self.port} ({exc}). "
                    "The viewer's script-editor WebSocket server starts on demand: in the viewer, "
                    "open an object's Contents and use 'Explore in IDE' / edit a script externally, "
                    "and make sure Debug Setting ExternalWebsocketSyncEnable is TRUE.",
                )
            threading.Thread(target=self._reader, args=(self.ws,), daemon=True, name="fs-ws-reader").start()
            log("connected; waiting for viewer handshake")
        if not self.ready.wait(timeout):
            err = self.auth_error or "viewer did not complete the handshake in time"
            self.disconnect()
            raise RPCError(-32002, err)
        if self.auth_error:
            raise RPCError(-32002, self.auth_error)

    def disconnect(self):
        with self.lock:
            self._disconnect_locked()

    def _disconnect_locked(self):
        if self.ws:
            self.ws.close()
        self.ws = None
        self.ready.clear()
        with self._pending_lock:
            for slot in self._pending.values():
                slot["error"] = RPCError(-32000, "connection to viewer closed")
                slot["event"].set()
            self._pending.clear()

    # -- outgoing -------------------------------------------------------------
    def _send(self, obj):
        ws = self.ws
        if ws is None:
            raise RPCError(-32000, "not connected to viewer")
        ws.send_text(json.dumps(obj))

    def call(self, method: str, params=None, timeout: float = 70.0):
        self.ensure()
        with self._pending_lock:
            rid = self._next_id
            self._next_id += 1
            slot = {"event": threading.Event(), "result": None, "error": None}
            self._pending[str(rid)] = slot
        msg = {"jsonrpc": "2.0", "method": method, "id": rid}
        if params is not None:
            msg["params"] = params
        self._send(msg)
        if not slot["event"].wait(timeout):
            with self._pending_lock:
                self._pending.pop(str(rid), None)
            raise RPCError(-32001, f"{method} timed out after {timeout:.0f}s")
        if slot["error"]:
            raise slot["error"]
        return slot["result"]

    # -- incoming -------------------------------------------------------------
    def _reader(self, ws: WebSocket):
        try:
            while True:
                text = ws.recv_text()
                try:
                    msg = json.loads(text)
                except json.JSONDecodeError:
                    log("bad JSON from viewer:", text[:200])
                    continue
                for m in msg if isinstance(msg, list) else [msg]:
                    try:
                        self._dispatch(ws, m)
                    except Exception:  # keep the reader alive
                        log("dispatch error:", traceback.format_exc())
        except (WSClosed, OSError) as exc:
            log("viewer connection closed:", exc)
        finally:
            if self.ws is ws:
                self.disconnect()

    def _dispatch(self, ws, m: dict):
        if "method" not in m:  # response to one of our calls
            with self._pending_lock:
                slot = self._pending.pop(str(m.get("id")), None)
            if slot is None:
                return
            if "error" in m and m["error"] is not None:
                e = m["error"]
                slot["error"] = RPCError(e.get("code", -32603), e.get("message", "error"), e.get("data"))
            else:
                slot["result"] = m.get("result")
            slot["event"].set()
            return

        method, params, rid = m["method"], m.get("params") or {}, m.get("id")
        if rid is not None:  # viewer -> us call
            try:
                result = self._handle_viewer_call(method, params)
                reply = {"jsonrpc": "2.0", "id": rid, "result": result}
            except RPCError as e:
                reply = {"jsonrpc": "2.0", "id": rid, "error": {"code": e.code, "message": e.message}}
            ws.send_text(json.dumps(reply))
        else:  # notification
            self._handle_notification(method, params)

    def _handle_viewer_call(self, method, params):
        if method == "session.handshake":
            self.handshake = dict(params)
            challenge_path = params.get("challenge", "")
            try:
                with open(challenge_path, "r", encoding="utf-8") as fh:
                    answer = fh.read().strip()
            except OSError as exc:
                self.auth_error = (
                    f"Could not read the viewer's challenge file ({challenge_path}): {exc}. "
                    "fs-mcp must run on the same Windows account as the viewer."
                )
                log(self.auth_error)
                self.ready.set()
                raise RPCError(-32002, "challenge file unreadable")
            log("handshake from", params.get("viewer_name"), params.get("viewer_version"),
                "agent", params.get("agent_name"))
            return {
                "client_name": SERVER_NAME,
                "client_version": "1.0",
                "protocol_version": params.get("protocol_version", "1.0"),
                "challenge_response": answer,
                "languages": params.get("languages", ["lsl", "luau"]),
                "features": {
                    "live_sync": False,
                    "error_reporting": True,
                    "unified_diagnostics": True,
                    "object_publish": True,
                    "commands": False,  # we call viewer commands; we expose none of our own
                    "debugging": False,
                    "breakpoints": False,
                },
            }
        if method == "system.ping":
            now = int(time.time() * 1000)
            return {"pong": "pong", "timestamp": params.get("timestamp", now), "server_time": now}
        if method == "system.getVersion":
            return {"client_name": SERVER_NAME, "client_version": SERVER_VERSION}
        if method == "system.status":
            return {"status": "OK"}
        if method == "system.listMethods":
            return ["system.getVersion", "system.listMethods", "system.ping", "system.status"]
        raise RPCError(-32601, f"Method not found: {method}")

    def _handle_notification(self, method, params):
        if method == "session.ok":
            log("session.ok - authenticated")
            self.ready.set()
            return
        if method == "session.disconnect":
            log("viewer sent session.disconnect:", params)
        if method == "meltonian.chat":
            with self.chat_cv:
                self.chat.append(params)
                self.chat_cv.notify_all()
            return
        if method == "object.publish":
            obj = params.get("object") or {}
            with self.publish_cv:
                if obj.get("object_id"):
                    self.published[obj["object_id"]] = obj
                self.publish_cv.notify_all()
        elif method == "object.unpublish":
            with self.publish_cv:
                self.published.pop(params.get("object_id"), None)
                self.publish_cv.notify_all()
        elif method == "object.update":
            with self.publish_cv:
                self._merge_update(params)
                self.publish_cv.notify_all()
        with self.events_lock:
            self.event_seq += 1
            self.events.append({"seq": self.event_seq, "time": time.strftime("%H:%M:%S"),
                                "method": method, "params": params})

    def _merge_update(self, upd: dict):
        obj = self.published.get(upd.get("object_id"))
        if obj is None:
            return
        for k in ("object_name", "object_description", "owner_id", "can_save_back", "inventory", "linked_objects"):
            if k in upd:
                obj[k] = upd[k]
        if "permissions" in upd:
            obj.setdefault("permissions", {}).update(upd["permissions"])
        for mod in ((upd.get("changes") or {}).get("linked_objects") or {}).get("modified", []) or []:
            for link in obj.get("linked_objects", []) or []:
                if link.get("link_id") == mod.get("link_id"):
                    for k, v in mod.items():
                        if k == "permissions":
                            link.setdefault("permissions", {}).update(v)
                        elif k != "link_id":
                            link[k] = v

    def wait_published(self, object_id: str, timeout: float):
        deadline = time.time() + timeout
        with self.publish_cv:
            while object_id not in self.published:
                left = deadline - time.time()
                if left <= 0:
                    return None
                self.publish_cv.wait(left)
            return self.published[object_id]


VIEWER = ViewerSession()


# ----------------------------------------------------------------------------
# tool helpers
# ----------------------------------------------------------------------------
def _summarize_object(obj: dict) -> dict:
    """Compact view of a PublishedObject: names, ids, script state."""

    def items(inv):
        out = []
        for it in inv or []:
            d = {"item_id": it.get("item_id"), "name": it.get("name"), "type": it.get("type")}
            if it.get("type") == "script":
                d["language"] = "luau" if it.get("subtype") == 1 else "lsl"
                for k in ("vm", "running", "faulted"):
                    if k in it:
                        d[k] = it[k]
            out.append(d)
        return out

    return {
        "object_id": obj.get("object_id"),
        "object_name": obj.get("object_name"),
        "region": obj.get("region"),
        "can_save_back": obj.get("can_save_back"),
        "root_prim": {"prim_id": obj.get("object_id"), "inventory": items(obj.get("inventory"))},
        "linked_prims": [
            {"prim_id": l.get("link_id"), "link_number": l.get("link_number"),
             "name": l.get("link_name"), "inventory": items(l.get("inventory"))}
            for l in obj.get("linked_objects", []) or []
        ],
    }


PERM_BITS = {"transfer": 0x2000, "modify": 0x4000, "copy": 0x8000, "move": 0x80000}


def _perm_mask(spec):
    """Accept an int mask or a list like ["copy","modify"]."""
    if spec is None:
        return None
    if isinstance(spec, int):
        return spec
    mask = 0
    for name in spec:
        if name.lower() not in PERM_BITS:
            raise ValueError(f"unknown permission '{name}' (use copy/modify/transfer/move)")
        mask |= PERM_BITS[name.lower()]
    return mask | PERM_BITS["move"]


def _drop_none(d: dict) -> dict:
    return {k: v for k, v in d.items() if v is not None}


# ----------------------------------------------------------------------------
# tools
# ----------------------------------------------------------------------------
def t_status(a):
    VIEWER.ensure()
    hs = VIEWER.handshake
    out = {k: hs.get(k) for k in ("viewer_name", "viewer_version", "agent_name", "agent_id",
                                  "languages", "features", "protocol_version")}
    out["endpoint"] = f"ws://{VIEWER.host}:{VIEWER.port}"
    try:
        out["viewer_methods"] = VIEWER.call("system.listMethods", timeout=10)
    except RPCError as e:
        out["viewer_methods_error"] = e.message
    return out


def t_list_objects(a):
    res = VIEWER.call("object.list", {}) or {}
    objs = res.get("objects", [])
    with VIEWER.publish_cv:
        for o in objs:
            if o.get("object_id"):
                VIEWER.published[o["object_id"]] = o
    if a.get("full"):
        return res
    return {"count": len(objs), "objects": [_summarize_object(o) for o in objs]}


def t_explore_object(a):
    oid = a["object_id"]
    VIEWER.call("object.request", {"object_id": oid})
    obj = VIEWER.wait_published(oid, float(a.get("wait_seconds", 20)))
    if obj is None:
        return {"requested": True, "published": False,
                "note": "Viewer accepted the request but has not published the object yet "
                        "(inventory still loading). Call fs_list_objects shortly."}
    return {"requested": True, "published": True, "object": _summarize_object(obj)}


def t_stop_exploring(a):
    return VIEWER.call("object.unpublish", {"object_id": a["object_id"]})


def t_read_item(a):
    return VIEWER.call("object.content.get", {"prim_id": a["prim_id"], "item_id": a["item_id"]}, timeout=40)


def t_save_item(a):
    params = _drop_none({"prim_id": a["prim_id"], "item_id": a["item_id"], "content": a["content"],
                         "vm": a.get("vm"), "running": a.get("running")})
    return VIEWER.call("object.content.save", params, timeout=75)


def t_create_item(a):
    params = _drop_none({"prim_id": a["prim_id"], "name": a["name"], "type": a["type"],
                         "vm": a.get("vm"), "text": a.get("text")})
    if params["type"] == "script" and "vm" not in params:
        params["vm"] = "mono"
    return VIEWER.call("object.item.create", params, timeout=40)


def t_delete_item(a):
    return VIEWER.call("object.item.delete", {"prim_id": a["prim_id"], "item_id": a["item_id"]})


def t_set_script_running(a):
    return VIEWER.call("object.script.set_running",
                       {"prim_id": a["prim_id"], "item_id": a["item_id"], "running": bool(a["running"])})


def t_reset_script(a):
    return VIEWER.call("object.script.reset", {"prim_id": a["prim_id"], "item_id": a["item_id"]})


def t_modify_prim(a):
    params = _drop_none({"prim_id": a["prim_id"], "name": a.get("name"), "description": a.get("description")})
    mask = _perm_mask(a.get("next_owner_permissions"))
    if mask is not None:
        params["permissions"] = {"next_owner": mask}
    return VIEWER.call("object.modify", params)


def t_modify_item(a):
    params = _drop_none({"prim_id": a["prim_id"], "item_id": a["item_id"],
                         "name": a.get("name"), "description": a.get("description")})
    mask = _perm_mask(a.get("next_owner_permissions"))
    if mask is not None:
        params["permissions"] = {"next_owner": mask}
    return VIEWER.call("object.item.modify", params)


def t_list_commands(a):
    return VIEWER.call("command.list", {})


def t_run_command(a):
    return VIEWER.call("command.execute", _drop_none({"command": a["command"], "params": a.get("params")}), timeout=75)


def _compact_event(e):
    m, p = e["method"], e["params"] or {}
    out = {"seq": e["seq"], "time": e["time"], "kind": m}
    if m in ("runtime.debug", "runtime.error"):
        out["object"] = p.get("object_name")
        out["object_id"] = p.get("object_id")
        out["message"] = p.get("message")
        if m == "runtime.error":
            out.update({k: p.get(k) for k in ("error", "line", "column")})
            item = p.get("item") or {}
            if item.get("name"):
                out["script"] = item["name"]
    elif m == "script.compiled":
        out.update({k: p.get(k) for k in ("script_id", "success", "running", "diagnostics") if k in p})
    elif m in ("object.publish",):
        o = p.get("object") or {}
        out.update({"object_id": o.get("object_id"), "object": o.get("object_name")})
    elif m in ("object.unpublish",):
        out.update({"object_id": p.get("object_id"), "reason": p.get("reason")})
    elif m == "object.update":
        out["object_id"] = p.get("object_id")
        out["changed"] = sorted(k for k in p if k != "object_id")
    else:
        out["params"] = p
    return out


def t_get_events(a):
    since = int(a.get("since_seq", 0))
    kinds = set(a.get("types") or [])
    limit = int(a.get("limit", 50))
    with VIEWER.events_lock:
        evs = [e for e in VIEWER.events if e["seq"] > since and (not kinds or e["method"] in kinds)]
        last = VIEWER.event_seq
    evs = evs[-limit:]
    if not a.get("full"):
        evs = [_compact_event(e) for e in evs]
    return {"connected": VIEWER.connected(), "last_seq": last, "events": evs}


# --- Phase 2: chat / agent / scene (needs the Meltonian viewer build) -------------
def _viewer_command(command, params=None, timeout=30):
    try:
        res = VIEWER.call("command.execute", _drop_none({"command": command, "params": params}), timeout=timeout)
    except RPCError as e:
        if "Unknown command" in e.message:
            raise RPCError(e.code, f"{command} is not in this viewer. It needs the Meltonian build "
                                   "with the Phase 2 bridge (fsmeltonianbridge.cpp).")
        raise
    return res


def _compact_chat(line):
    d = {k: line.get(k) for k in ("seq", "time", "from", "type", "text")}
    if line.get("emote"):
        d["emote"] = True
    if line.get("source") != "agent":
        d["source"] = line.get("source")
    if line.get("is_self"):
        d["is_self"] = True
    if "distance" in line:
        d["distance"] = line["distance"]
    return d


def t_agent_status(a):
    return _viewer_command("viewer.agent.status")


def t_nearby_avatars(a):
    return _viewer_command("viewer.nearby.avatars", _drop_none({"range": a.get("range")}))


def t_chat_recent(a):
    params = _drop_none({"since_seq": a.get("since_seq"), "limit": a.get("limit", 50)})
    res = _viewer_command("viewer.chat.recent", params)
    lines = res.get("lines", [])
    if not a.get("include_objects", True):
        lines = [l for l in lines if l.get("source") == "agent"]
    if not a.get("full"):
        lines = [_compact_chat(l) for l in lines]
    return {"last_seq": res.get("last_seq"), "lines": lines}


def t_chat_wait(a):
    """Block until chat newer than since_seq arrives (pushed by the viewer), or timeout."""
    VIEWER.ensure()
    since = int(a.get("since_seq", 0))
    timeout = min(float(a.get("timeout", 60)), 300.0)
    ignore_self = a.get("ignore_self", True)
    deadline = time.time() + timeout

    def fresh():
        return [l for l in VIEWER.chat if l.get("seq", 0) > since
                and not (ignore_self and l.get("is_self"))
                and l.get("type") not in ("owner_say", "radar")]

    with VIEWER.chat_cv:
        lines = fresh()
        while not lines:
            left = deadline - time.time()
            if left <= 0 or not VIEWER.connected():
                break
            VIEWER.chat_cv.wait(min(left, 5))
            lines = fresh()
        last = VIEWER.chat[-1]["seq"] if VIEWER.chat else since
    return {"timed_out": not lines, "last_seq": max(last, since), "lines": [_compact_chat(l) for l in lines]}


def t_chat_send(a):
    params = _drop_none({"text": a["text"], "channel": a.get("channel"), "volume": a.get("volume"),
                         "animate": a.get("animate")})
    return _viewer_command("viewer.chat.send", params)


def t_rp_characters(a):
    return _viewer_command("viewer.rp.characters")


def t_rp_character(a):
    return _viewer_command("viewer.rp.character", {"id": a["id"]})


def t_rp_set_doc_url(a):
    return _viewer_command("viewer.rp.set_doc_url", {"id": a["id"], "url": a["url"]})


def t_chat_typing(a):
    return _viewer_command("viewer.chat.typing", {"on": bool(a.get("on", True))})


def t_raw_call(a):
    return VIEWER.call(a["method"], a.get("params"), timeout=float(a.get("timeout", 70)))


def t_disconnect(a):
    VIEWER.disconnect()
    return {"disconnected": True}


ID = {"type": "string", "description": "UUID"}
PRIM_ITEM = {"prim_id": {**ID, "description": "UUID of the prim (root or child) holding the item"},
             "item_id": {**ID, "description": "Inventory item UUID"}}
PERMS = {"description": "Next-owner permissions: list of 'copy','modify','transfer' or a raw int mask",
         "oneOf": [{"type": "array", "items": {"type": "string"}}, {"type": "integer"}]}

TOOLS = {
    "fs_status": (t_status, "Connect to the running viewer and report viewer/agent info and available JSON-RPC methods.",
                  {}, [], True),
    "fs_list_objects": (t_list_objects, "List in-world objects currently published ('explored') by the viewer, with their scripts and notecards (prim_id/item_id for each).",
                        {"full": {"type": "boolean", "description": "Return raw viewer payload instead of the summary"}}, [], True),
    "fs_explore_object": (t_explore_object, "Ask the viewer to publish (explore) an in-world object by its root UUID so its contents can be read/edited. Requires modify permission. Waits for the object to load.",
                          {"object_id": {**ID, "description": "Root prim UUID"},
                           "wait_seconds": {"type": "number", "description": "How long to wait for publish (default 20)"}},
                          ["object_id"], False),
    "fs_stop_exploring": (t_stop_exploring, "Stop exploring (unpublish) an object.",
                          {"object_id": ID}, ["object_id"], False),
    "fs_read_item": (t_read_item, "Read the text of a script or notecard in a published object. Scripts need copy+modify permission.",
                     PRIM_ITEM, ["prim_id", "item_id"], True),
    "fs_save_item": (t_save_item, "Save new text into a script or notecard. Scripts are compiled by the viewer; the result includes 'compiled' and compiler 'diagnostics'. Overwrites the existing content.",
                     {**PRIM_ITEM, "content": {"type": "string", "description": "Full new source/body text"},
                      "vm": {"type": "string", "enum": ["mono", "lsl2", "luau"], "description": "Scripts: compile target (default: keep/infer)"},
                      "running": {"type": "boolean", "description": "Scripts: run state after compile (default: unchanged)"}},
                     ["prim_id", "item_id", "content"], False),
    "fs_create_item": (t_create_item, "Create a new script or notecard in a prim of a published object.",
                       {"prim_id": ID, "name": {"type": "string", "description": "Inventory name, no file extension"},
                        "type": {"type": "string", "enum": ["script", "notecard"]},
                        "vm": {"type": "string", "enum": ["mono", "lsl2", "luau"], "description": "Scripts only (default mono)"},
                        "text": {"type": "string", "description": "Notecards only: initial text"}},
                       ["prim_id", "name", "type"], False),
    "fs_delete_item": (t_delete_item, "Delete a script or notecard from a prim's inventory. Irreversible.",
                       PRIM_ITEM, ["prim_id", "item_id"], False),
    "fs_set_script_running": (t_set_script_running, "Start or stop a script. 'success' means the request was sent; confirm via fs_get_events / fs_list_objects.",
                              {**PRIM_ITEM, "running": {"type": "boolean"}}, ["prim_id", "item_id", "running"], False),
    "fs_reset_script": (t_reset_script, "Reset a script (clears state, restarts from state_entry).",
                        PRIM_ITEM, ["prim_id", "item_id"], False),
    "fs_modify_prim": (t_modify_prim, "Change a prim's name, description, or next-owner permissions.",
                       {"prim_id": ID, "name": {"type": "string"}, "description": {"type": "string"},
                        "next_owner_permissions": PERMS}, ["prim_id"], False),
    "fs_modify_item": (t_modify_item, "Change an inventory item's name, description, or next-owner permissions.",
                       {**PRIM_ITEM, "name": {"type": "string"}, "description": {"type": "string"},
                        "next_owner_permissions": PERMS}, ["prim_id", "item_id"], False),
    "fs_list_commands": (t_list_commands, "List viewer commands available through fs_run_command (e.g. viewer.teleport, viewer.camera.focus).",
                         {}, [], True),
    "fs_run_command": (t_run_command, "Run a named viewer command (see fs_list_commands), e.g. viewer.camera.focus {object_id}.",
                       {"command": {"type": "string"}, "params": {"type": "object"}}, ["command"], False),
    "fs_get_events": (t_get_events, "Read buffered viewer notifications: runtime.debug (llOwnerSay/debug chat), runtime.error, script.compiled, object.publish/update/unpublish. Use since_seq to read only new ones.",
                      {"since_seq": {"type": "integer", "description": "Only events after this sequence number"},
                       "types": {"type": "array", "items": {"type": "string"}, "description": "Filter by method name"},
                       "limit": {"type": "integer", "description": "Max events (default 50)"},
                       "full": {"type": "boolean", "description": "Raw payloads instead of the compact form"}}, [], True),
    "fs_agent_status": (t_agent_status, "Your avatar's region, parcel, position, name and the current chat sequence number.",
                        {}, [], True),
    "fs_nearby_avatars": (t_nearby_avatars, "Avatars near you with display/user names and distance in metres.",
                          {"range": {"type": "number", "description": "Radius in metres (default 96)"}}, [], True),
    "fs_chat_recent": (t_chat_recent, "Recent local chat from the viewer's buffer (last 500 lines), newest last. Includes object chat (RP titlers/chatters speak as objects).",
                       {"since_seq": {"type": "integer", "description": "Only lines after this sequence number"},
                        "limit": {"type": "integer", "description": "Max lines (default 50)"},
                        "include_objects": {"type": "boolean", "description": "Include object chat (default true)"},
                        "full": {"type": "boolean", "description": "Raw lines with ids"}}, [], True),
    "fs_chat_wait": (t_chat_wait, "Wait for new local chat after since_seq (pushed live by the viewer), up to timeout seconds. Use for following an RP scene.",
                     {"since_seq": {"type": "integer"}, "timeout": {"type": "number", "description": "Seconds, max 300 (default 60)"},
                      "ignore_self": {"type": "boolean", "description": "Skip your own lines (default true)"}}, [], True),
    "fs_chat_send": (t_chat_send, "Send local chat AS THE USER'S AVATAR. Only send text the user has explicitly approved, word for word, in this conversation. Start text with /me for an emote; channel 4 or 3 reaches RP titler chatters.",
                     {"text": {"type": "string"}, "channel": {"type": "integer", "description": "Default 0 (public)"},
                      "volume": {"type": "string", "enum": ["say", "whisper", "shout"]},
                      "animate": {"type": "boolean", "description": "Talk animation on channel 0 (default true)"}},
                     ["text"], False),
    "fs_chat_typing": (t_chat_typing, "Show (on=true) or clear the typing indicator over your avatar, e.g. while a post is being drafted.",
                       {"on": {"type": "boolean"}}, [], False),
    "fs_rp_characters": (t_rp_characters, "List the user's RP Assist characters (id, name, regions, draft, Google Doc link).", {}, [], True),
    "fs_rp_character": (t_rp_character, "One RP Assist character's full sheet (fields and readable text), e.g. to save it to Google Docs.",
                        {"id": {"type": "string"}}, ["id"], True),
    "fs_rp_set_doc_url": (t_rp_set_doc_url, "Store the Google Doc URL a character sheet was saved to; the Builder tab then shows Open doc.",
                          {"id": {"type": "string"}, "url": {"type": "string"}}, ["id", "url"], False),
    "fs_raw_call": (t_raw_call, "Escape hatch: call any viewer JSON-RPC method directly.",
                    {"method": {"type": "string"}, "params": {"type": "object"}, "timeout": {"type": "number"}},
                    ["method"], False),
    "fs_disconnect": (t_disconnect, "Drop the connection to the viewer (it reconnects on the next call).", {}, [], False),
}


# ----------------------------------------------------------------------------
# MCP stdio server
# ----------------------------------------------------------------------------
SUPPORTED_PROTOCOLS = ["2025-06-18", "2025-03-26", "2024-11-05"]


def _tool_list():
    out = []
    for name, (_, desc, props, required, readonly) in TOOLS.items():
        out.append({
            "name": name,
            "description": desc,
            "inputSchema": {"type": "object", "properties": props, "required": required},
            "annotations": {"readOnlyHint": readonly, "openWorldHint": True},
        })
    return out


def _write(obj):
    sys.stdout.buffer.write((json.dumps(obj) + "\n").encode("utf-8"))
    sys.stdout.buffer.flush()


def _handle(msg):
    method, rid = msg.get("method"), msg.get("id")
    if method is None or rid is None:
        return None  # notifications (initialized, cancelled) need no reply
    if method == "initialize":
        req = (msg.get("params") or {}).get("protocolVersion")
        ver = req if req in SUPPORTED_PROTOCOLS else SUPPORTED_PROTOCOLS[0]
        return {"jsonrpc": "2.0", "id": rid, "result": {
            "protocolVersion": ver,
            "capabilities": {"tools": {"listChanged": False}},
            "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
            "instructions": "Bridge to the user's running Firestorm viewer. Start with fs_status. "
                            "Object contents are only addressable after the object is published "
                            "(fs_explore_object or 'Explore in IDE' in the viewer).",
        }}
    if method == "ping":
        return {"jsonrpc": "2.0", "id": rid, "result": {}}
    if method == "tools/list":
        return {"jsonrpc": "2.0", "id": rid, "result": {"tools": _tool_list()}}
    if method == "tools/call":
        p = msg.get("params") or {}
        name, args = p.get("name"), p.get("arguments") or {}
        if name not in TOOLS:
            return {"jsonrpc": "2.0", "id": rid, "error": {"code": -32602, "message": f"Unknown tool: {name}"}}
        try:
            result = TOOLS[name][0](args)
            text, is_err = json.dumps(result, indent=1, ensure_ascii=False), False
        except RPCError as e:
            text, is_err = json.dumps({"error": {"code": e.code, "message": e.message}}), True
        except (KeyError, ValueError, TypeError) as e:
            text, is_err = f"Bad arguments: {e}", True
        except Exception as e:  # noqa: BLE001
            log("tool error:", traceback.format_exc())
            text, is_err = f"Internal error: {e}", True
        return {"jsonrpc": "2.0", "id": rid, "result": {"content": [{"type": "text", "text": text}], "isError": is_err}}
    if method in ("resources/list", "prompts/list"):
        key = method.split("/")[0]
        return {"jsonrpc": "2.0", "id": rid, "result": {key: []}}
    return {"jsonrpc": "2.0", "id": rid, "error": {"code": -32601, "message": f"Method not found: {method}"}}


def main():
    log(f"{SERVER_NAME} {SERVER_VERSION} starting; viewer endpoint ws://{DEFAULT_HOST}:{DEFAULT_PORT}")
    # Tool calls can block (asset fetch, compile); run each in its own thread so pings still flow.
    for raw in sys.stdin.buffer:
        line = raw.decode("utf-8", errors="replace").strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except json.JSONDecodeError:
            _write({"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "Parse error"}})
            continue

        def run(m=msg):
            resp = _handle(m)
            if resp is not None:
                with _out_lock:
                    _write(resp)

        if msg.get("method") == "tools/call":
            threading.Thread(target=run, daemon=True).start()
        else:
            run()
    VIEWER.disconnect()


_out_lock = threading.Lock()

if __name__ == "__main__":
    main()
