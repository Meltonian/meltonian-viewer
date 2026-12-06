# RP Assist ⇄ Meltonian viewer: integration design

Status: draft, Dec 5 2026. Phase 2 viewer code (chat stream, chat send, typing,
agent status, nearby avatars) is written but not yet built.

## Where RP Assist is today

- **rpserver.py** runs on the Ubuntu box and is reachable through Tailscale Funnel.
  It holds scenes, characters, drafting with Claude, test mode and two-week log
  retention.
- **Web app** (any device): scene view, turn alerts, drafting and refining, character
  management.
- **Relay HUD (LSL):** listens to local chat, POSTs it to the server, and polls for
  "Send in world" posts, which it speaks under the character's name.
- **Titler:** `/4` emote as the character, `/3` scene narration, `~ writing ~`, AFK,
  per-sim character sync.

## What the LSL relay can't do well

| Problem | Cause |
| ------- | ----- |
| Throttling and queue backups under busy chat | llHTTPRequest limits per object and per owner |
| JSON-escaping breakage (the quote bug) | Hand-built JSON in LSL |
| Silent stops in no-script parcels | Attachment scripts are suspended there |
| Lost detail | `listen` doesn't report whisper/say/shout, emote style, or reliable distance |
| Only works while worn | The HUD has to be attached |

The viewer already has every chat line, with its type, emote style, speaker
and distance, and it doesn't throttle.

## Proposed architecture

```
Firestorm-Meltonian ──ws://127.0.0.1:9020──┬── fs-mcp ── Claude (desktop sessions)
   (meltonian.chat stream,                 │
    viewer.chat.send/typing)               └── rp-link ──tailnet HTTPS── rpserver.py ── web app
```

**rp-link** is a new small Python companion. It has no dependencies and uses the
same WebSocket and auth code as fs-mcp. It runs on whichever PC is running the
viewer and acts as a second client of the viewer's server, which supports
several connections at once.

1. **Chat in:** it subscribes to `meltonian.chat` and batches lines to rpserver's
   existing relay-ingest endpoint, in the same format the HUD sends. That way the
   server needs little or no change. It connects over the tailnet address, so
   Funnel isn't needed for this leg.
2. **Posts out:** it polls the existing "Send in world" queue and sends each post
   with `viewer.chat.send` on **channel 4**, so the titler re-speaks it under the
   character's name, exactly as now. Clicking Send in the web app stays the
   explicit approval. rp-link never sends anything you didn't queue.
3. **Typing:** when a draft starts, it calls `viewer.chat.typing on`, which shows
   the real typing indicator over your avatar that other RPers already watch for.
   It clears when the post is sent or abandoned.
4. **Context:** it sends `viewer.agent.status` (region, parcel) and
   `viewer.nearby.avatars` with each batch, so the server knows the sim (for
   character auto-switch) and who's actually in the scene.

The relay HUD stays as the fallback for other viewers, other computers, or when
rp-link isn't running. The server should de-duplicate if both are active (key on
speaker + text + time window).

**Claude via fs-mcp** is the second path, for desktop sessions: Claude follows
the scene live with `fs_chat_wait`, drafts with you in the conversation, and
posts only text you approve. It complements the web app rather than replacing it.

## Improvements this unlocks

1. **Reliable capture:** no HTTP throttling, no escaping bugs, works in
   no-script parcels.
2. **Accurate parsing:** whisper/say/shout and the emote flag come from the
   viewer, so no guessing from text. That ends the "emote containing a colon"
   class of bugs.
3. **Scene membership:** avatars within about 20 m who've posted recently make
   up the scene. Distance on each line lets the server ignore spill-over chat
   from a neighbouring scene.
4. **Turn detection with typing awareness** *(needs one more viewer hook)*: emit
   `meltonian.typing` when other avatars start or stop typing. "Tenne is typing…"
   means hold, and the turn alert waits.
5. **Long posts split cleanly:** the viewer splits at 1023 bytes, mid-word.
   rp-link should split at sentence boundaries before sending, then send each
   piece through `/4`.
6. **Character auto-switch by region** straight from the viewer, no titler
   round trip.
7. **RP Assist inside the viewer:** first step, no C++ needed: a toolbar button
   that opens the RP Assist web app in Firestorm's built-in browser floater. A
   later step is a native floater with the current draft and Send / Edit /
   Regenerate buttons.
8. **OOC IMs** *(later viewer hook)*: stream IMs from scene partners so OOC
   coordination shows up next to the scene.

## Privacy and safety

- The viewer buffer is memory only (500 lines) and is served only on localhost
  to clients that pass the challenge-file check.
- rp-link sends chat only to your own rpserver. The existing two-week retention
  still applies there.
- `MeltonianBridgeAllowChatSend = FALSE` makes the viewer refuse every send, for
  any client.
- Posting is always an explicit action you take: Send in the web app, or
  approving text with Claude.

## Next steps

1. Build and test Phase 2: chat stream, send, typing, status, nearby.
2. Get the current rpserver.py and relay HUD source (latest tarball), so rp-link
   uses the real ingest and send-queue endpoints.
3. Write rp-link and test it against a copy of rpserver locally.
4. Viewer hook: `meltonian.typing` events for other avatars.
5. Server: de-duplication, scene membership by distance, typing-aware turn alerts.
6. Toolbar button that opens RP Assist in the viewer's browser.
