#!/usr/bin/env python3
"""
rp-link: connects the Meltonian Firestorm viewer to RP Assist, replacing the
in-world relay HUD.

    viewer (meltonian.chat stream) --> rp_link.py --> rpserver.py  /hud/ingest
    viewer <-- titler link channel <-- "Send in world" posts, titler sync

It speaks the HUD's protocol exactly (same endpoint, secret header and enc=1
URL-escaped fields), so rpserver needs no changes. Posts are said by your RP
titler under your character's name, through the titler's private link channel
(needs rp_titler.lsl v2). Test-mode partner replies are shown only to you, in
your own nearby chat.

Turn the relay HUD OFF while rp-link runs, or the server gets every line twice.

Config: rp_link.json next to this file (see rp_link.example.json).
Run:    python rp_link.py            (Ctrl+C to stop; it tells the server you've gone)
"""

from __future__ import annotations

import json
import os
import signal
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
os.environ.setdefault("FS_MCP_LOG", os.path.join(HERE, "rp_link.log"))
sys.path.insert(0, HERE)
import fs_mcp  # noqa: E402  (WebSocket client, viewer auth, chat buffer)

log = fs_mcp.log
RPCError = fs_mcp.RPCError

DEFAULTS = {
    "url": "",                 # e.g. https://yourbox.your-tailnet.ts.net  (or http://100.x.y.z:8765 on the tailnet)
    "secret": "",              # python3 rpserver.py show-secret
    "test": False,             # RP test mode: Claude plays scene partners, replies shown only to you
    "poll_seconds": 3,
    "post_via": "titler",      # "titler" (says under your character's name) or "avatar" (your own name)
    "typing_indicator": True,  # show the real typing indicator while you're drafting in RP Assist
    "max_distance": 0,         # ignore speakers farther than this many metres (0 = no limit)
    "verify_tls": True,
}

CHAT_TYPES = {"say", "whisper", "shout"}  # channel-0 chat; drops owner_say, IMs, radar, region_say_to


def link_channel(agent_id: str) -> int:
    """The titler's private link channel, derived from your key (must match rp_titler.lsl)."""
    return 0x10000000 + int(agent_id.replace("-", "")[0:6], 16)


q = lambda s: urllib.parse.quote(str(s), safe="")  # noqa: E731
uq = lambda s: urllib.parse.unquote(str(s))        # noqa: E731


class RPLink:
    def __init__(self, cfg: dict):
        self.cfg = cfg
        self.viewer = fs_mcp.VIEWER
        self.last_seq = 0
        self.stop = threading.Event()
        self.titler_sync = ""
        self.titler_sent = 0.0
        self.typing = False
        self.character = ""
        self.region = ""
        self.owner = ""
        self.failures = 0
        self.pending: list[dict] = []   # HUD-format lines not yet accepted by the server
        # Lines we just had the titler say. The server already recorded them as your post, and
        # (unlike the HUD, which never hears itself) the viewer hears the titler, so skip the echo.
        self.echo: list[tuple[float, str]] = []

    # -- viewer ---------------------------------------------------------------
    def command(self, name, params=None, timeout=15):
        return self.viewer.call("command.execute", fs_mcp._drop_none({"command": name, "params": params}),
                                timeout=timeout)

    def connect_viewer(self):
        self.viewer.ensure()
        st = self.command("viewer.agent.status")
        self.owner = st.get("display_name") or self.viewer.handshake.get("agent_name", "")
        self.region = st.get("region", "")
        # skip chat that happened before we started; the server only wants the live scene
        self.last_seq = max(self.last_seq, int(st.get("chat_seq", 0)))
        log(f"viewer connected: {self.owner} in {self.region}; link channel {link_channel(self.agent_id)}")

    @property
    def agent_id(self) -> str:
        return str(self.viewer.handshake.get("agent_id", ""))

    def new_lines(self) -> list[dict]:
        """Lines pushed by the viewer since last time, converted to the HUD's format."""
        with self.viewer.chat_cv:
            fresh = [l for l in self.viewer.chat if l.get("seq", 0) > self.last_seq]
        if fresh:
            self.last_seq = fresh[-1]["seq"]
        out = []
        maxd = float(self.cfg.get("max_distance") or 0)
        for l in fresh:
            if l.get("type") not in CHAT_TYPES or l.get("source") not in ("agent", "object"):
                continue
            if maxd and l.get("distance") is not None and l["distance"] > maxd and not l.get("is_self"):
                continue
            text = l.get("text") or ""
            if l.get("emote") and not text.startswith("/me"):
                text = "/me" + text            # the viewer strips "/me"; the server expects it
            is_obj = l.get("source") == "object"
            if l.get("is_self") or l.get("owned_by_self"):
                now = time.time()
                self.echo = [(t, m) for t, m in self.echo if now - t < 90]
                hit = next((i for i, (_, m) in enumerate(self.echo) if m.strip() == text.strip()), None)
                if hit is not None:
                    del self.echo[hit]
                    continue
            name = (l.get("display_name") if not is_obj else None) or l.get("from") or "?"
            out.append({
                "t": int(time.time()),
                "n": name,
                "u": (l.get("user_name") if not is_obj else None) or l.get("from") or name,
                "id": l.get("from_id") or "",
                "m": text,
                "me": bool(l.get("is_self") or l.get("owned_by_self")),
                "obj": is_obj,
            })
        return out

    # -- server ---------------------------------------------------------------
    def post(self, lines: list[dict], on=True) -> dict:
        body = {
            "region": q(self.region), "on": on, "test": bool(self.cfg.get("test")) and on, "enc": 1,
            "owner": q(self.owner),
            "lines": [{**l, "n": q(l["n"]), "u": q(l["u"]), "id": q(l["id"]), "m": q(l["m"])} for l in lines],
        }
        req = urllib.request.Request(
            self.cfg["url"].rstrip("/") + "/hud/ingest", data=json.dumps(body).encode(),
            headers={"Content-Type": "application/json", "X-RP-Secret": self.cfg["secret"],
                     "User-Agent": "rp-link/1.0"}, method="POST")
        ctx = None
        if not self.cfg.get("verify_tls", True):
            import ssl
            ctx = ssl._create_unverified_context()
        with urllib.request.urlopen(req, timeout=15, context=ctx) as r:
            return json.loads(r.read().decode("utf-8"))

    # -- in-world output ------------------------------------------------------
    def link_say(self, text: str):
        self.command("viewer.chat.send", {"text": text, "channel": link_channel(self.agent_id), "animate": False})

    def handle_response(self, r: dict):
        enc = bool(r.get("enc"))
        dec = uq if enc else str
        self.character = dec(r.get("character", "")) or ""

        for line in r.get("say") or []:          # test-mode partner replies: only you see them
            self.command("viewer.chat.show", {"text": "[RP test] " + dec(line)})

        out = [dec(x) for x in (r.get("out") or [])]
        if out:
            who = dec(r.get("outn", "")) or self.character
            via_titler = self.cfg.get("post_via") != "avatar"
            if via_titler:
                self.link_say("RPAN|" + q(who))   # name first, so each post line keeps its full 1000 bytes
            for line in out:
                if via_titler:
                    self.link_say("RPAS|" + line)
                else:
                    self.command("viewer.chat.send", {"text": line})
                self.echo.append((time.time(), line))
                time.sleep(0.4)                   # keep multi-part posts in order
            log(f"posted {len(out)} line(s) as {who}")

        if enc and "tn" in r:                     # titler sync, as the HUD does it (fields stay escaped)
            sync = f"RPA1|{r['tn']}|{r.get('tt', '')}|{r.get('tl', '')}|{r.get('wr', 0)}"
            if sync != self.titler_sync or time.time() - self.titler_sent > 30:
                self.link_say(sync)
                self.titler_sync, self.titler_sent = sync, time.time()

        if self.cfg.get("typing_indicator", True):
            drafting = bool(int(r.get("wr", 0) or 0))
            if drafting or self.typing != drafting:
                # re-assert every poll while drafting; the viewer lets typing lapse otherwise
                self.command("viewer.chat.typing", {"on": drafting})
                self.typing = drafting

    # -- main loop --------------------------------------------------------------
    def run(self):
        log(f"rp-link starting; server {self.cfg['url']}")
        poll = max(1.0, float(self.cfg.get("poll_seconds", 3)))
        status_every, last_status = 15.0, 0.0
        while not self.stop.is_set():
            try:
                if not self.viewer.connected():
                    self.connect_viewer()
                if time.time() - last_status > status_every:
                    st = self.command("viewer.agent.status")
                    self.region = st.get("region", self.region)
                    self.owner = st.get("display_name") or self.owner
                    last_status = time.time()
                self.pending += self.new_lines()
                batch, self.pending = self.pending[:150], self.pending[150:]
                try:
                    resp = self.post(batch)
                except Exception:
                    self.pending = batch + self.pending   # keep them for the next try
                    self.pending = self.pending[-1000:]
                    raise
                if self.failures:
                    log("server reachable again")
                    self.command("viewer.chat.show", {"text": "[rp-link] Connected to RP Assist again."})
                self.failures = 0
                self.handle_response(resp)
            except RPCError as e:
                log("viewer:", e.message)
                self.viewer.disconnect()
                self.stop.wait(10)
                continue
            except urllib.error.HTTPError as e:
                self.failures += 1
                msg = {401: "server rejected the secret", 429: "server says slow down"}.get(e.code, f"server error {e.code}")
                log(msg)
                if self.failures == 3:
                    self._notice(f"[rp-link] {msg}. Check rp_link.json and the server.")
            except (urllib.error.URLError, OSError, ValueError) as e:
                self.failures += 1
                log("server unreachable:", e)
                if self.failures == 3:
                    self._notice(f"[rp-link] Can't reach RP Assist ({e}). Retrying.")
            self.stop.wait(poll)
        self.shutdown()

    def _notice(self, text):
        try:
            self.command("viewer.chat.show", {"text": text})
        except Exception:  # noqa: BLE001
            pass

    def shutdown(self):
        log("rp-link stopping")
        try:
            self.post([], on=False)                 # tells the server the relay is off
        except Exception as e:  # noqa: BLE001
            log("could not tell the server:", e)
        try:
            if self.viewer.connected():
                if self.typing:
                    self.command("viewer.chat.typing", {"on": False})
                self.link_say("RPA0")
                self.command("viewer.chat.show", {"text": "[rp-link] Stopped."})
        except Exception:  # noqa: BLE001
            pass
        self.viewer.disconnect()


def load_config() -> dict:
    path = os.environ.get("RP_LINK_CONFIG", os.path.join(HERE, "rp_link.json"))
    if not os.path.exists(path):
        sys.exit(f"Missing {path}. Copy rp_link.example.json to rp_link.json and fill in url and secret.")
    with open(path, encoding="utf-8") as fh:
        cfg = {**DEFAULTS, **json.load(fh)}
    if not cfg["url"] or not cfg["secret"]:
        sys.exit("rp_link.json needs url and secret (python3 rpserver.py show-secret).")
    if "://" not in cfg["url"]:
        cfg["url"] = "https://" + cfg["url"]
    return cfg


def main():
    link = RPLink(load_config())
    signal.signal(signal.SIGINT, lambda *_: link.stop.set())
    if hasattr(signal, "SIGBREAK"):
        signal.signal(signal.SIGBREAK, lambda *_: link.stop.set())
    print("rp-link running. Turn the relay HUD off. Ctrl+C to stop.", flush=True)
    link.run()


if __name__ == "__main__":
    main()
