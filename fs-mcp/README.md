# fs-mcp: MCP bridge to the Firestorm viewer

Lets Claude work with the running viewer through the viewer's built-in
external-editor JSON-RPC WebSocket server (`ws://127.0.0.1:9020`).

```
Claude  <-stdio MCP->  fs_mcp.py  <-WebSocket JSON-RPC->  Firestorm (custom build)
```

Pure Python standard library. No `pip install` is needed.

## Requirements

- **The custom Firestorm build.** The WebSocket server is new and is not in
  Firestorm Release 7.2.5 or earlier. It's in the current source we're building
  in `D:\FirestormBuild`.
- The bridge must run on the same Windows account as the viewer. The viewer
  authenticates clients by asking them to read a one-time code from a temp file
  that only that account can read.

## Register it with Claude desktop

Add this to `mcpServers` in `%APPDATA%\Claude\claude_desktop_config.json`
(next to the bsim and starship entries), then restart Claude desktop:

```json
"firestorm": {
  "command": "D:\\FirestormBuild\\venv\\Scripts\\python.exe",
  "args": ["D:\\FirestormBuild\\fs-mcp\\fs_mcp.py"]
}
```

Optional environment overrides: `FS_MCP_PORT` (default 9020), `FS_MCP_HOST`,
`FS_MCP_LOG` (default `fs_mcp.log` next to the script).

## Meltonian build settings (Debug Settings)

| Setting | Default | Effect |
| ------- | ------- | ------ |
| `MeltonianBridgeAutoStart` | TRUE | Start the WebSocket server at login |
| `MeltonianBridgeExploreWithoutIDE` | TRUE | Explore in IDE shares with the bridge instead of launching VS Code |
| `MeltonianBridgeChatStream` | TRUE | Push local chat to the bridge |
| `MeltonianBridgeAllowChatSend` | TRUE | Allow `fs_chat_send`; set FALSE to make the bridge read-only for chat |

## Starting the viewer side (stock source / Phase 1 build)

In the stock source the viewer starts its WebSocket server **on demand**, not at
login. It starts the first time you do one of these:

- Edit an object, open the Contents tab, and use **Explore in IDE**, or
- Open a script and edit it externally.

You'll see an "external editor server started" notification. From then on
the bridge can connect. (Phase 2 adds a setting to start it at login.)

Check that Debug Setting `ExternalWebsocketSyncEnable` is TRUE (the default)
and `ExternalWebsocketSyncLocal` is TRUE (localhost only; keep it that way).

## Tools

| Tool | What it does |
| ---- | ------------ |
| `fs_status` | Connect; viewer version, agent, features, available methods |
| `fs_list_objects` | Objects currently explored, with prim/item IDs of scripts and notecards |
| `fs_explore_object` | Explore an object by root UUID (needs modify perms) |
| `fs_stop_exploring` | Stop exploring an object |
| `fs_read_item` | Read a script/notecard (scripts need copy+modify) |
| `fs_save_item` | Save a script/notecard; returns compile result and diagnostics |
| `fs_create_item` / `fs_delete_item` | Add or remove a script/notecard |
| `fs_set_script_running` / `fs_reset_script` | Run state / reset |
| `fs_modify_prim` / `fs_modify_item` | Name, description, next-owner permissions |
| `fs_list_commands` / `fs_run_command` | Viewer commands (teleport to object, camera focus, recompile/reset all, save back) |
| `fs_get_events` | Buffered llOwnerSay/debug output, runtime errors, compile results, object updates |
| `fs_agent_status` | Region, parcel, position, name *(Meltonian build)* |
| `fs_nearby_avatars` | Avatars in range with names and distances *(Meltonian build)* |
| `fs_chat_recent` | Last 500 lines of local chat, including object chat *(Meltonian build)* |
| `fs_chat_wait` | Wait for new local chat, pushed live by the viewer *(Meltonian build)* |
| `fs_chat_send` | Say/whisper/shout/emote as your avatar, only text you've approved *(Meltonian build)* |
| `fs_chat_typing` | Show or clear the typing indicator *(Meltonian build)* |
| `fs_raw_call` | Call any viewer JSON-RPC method directly |
| `fs_disconnect` | Drop the connection |

Objects must be **explored** before their contents can be read or changed.
Use `fs_explore_object`, or Explore in IDE in the viewer.

## Troubleshooting

- *Cannot reach the viewer*: the server hasn't been started yet (see above),
  or the viewer is not the custom build.
- *Could not read the viewer's challenge file*: the bridge is running under a
  different account from the viewer.
- Log: `D:\FirestormBuild\fs-mcp\fs_mcp.log`.

## rp-link (RP Assist through the viewer)

`rp_link.py` replaces the in-world relay HUD. It reads the viewer's chat stream,
sends it to rpserver's `/hud/ingest` with the HUD's own protocol (so the
server needs no changes), and says your "Send in world" posts through your RP
titler under your character's name. Test-mode partner replies appear only in
your own nearby chat. While you're drafting in RP Assist, your avatar shows the
real typing indicator.

1. Update the titler script in-world to **rp_titler.lsl v2**
   (`D:\FirestormBuild\rpassist\rp_titler.lsl`). It adds a private link channel.
2. Copy `rp_link.example.json` to `rp_link.json`, then fill in `url` and `secret`.
3. Turn the relay HUD **off** (or take it off), then run `run_rp_link.bat`.

Needs the Meltonian viewer build with the Phase 2 bridge. Log: `rp_link.log`.
