# Claude bridge (fs-mcp)

The Claude bridge lets Claude work with a running Meltonian Viewer: read local chat
and the RP scene, see who is nearby, read and edit scripts and notecards in objects
you can modify, and say things in chat **only after you approve the exact text**.

It is optional. Nothing in the viewer needs it, and it only runs if you set it up.

```
Claude (desktop app or Claude Code)  <-MCP->  fs_mcp.py  <-local WebSocket->  Meltonian Viewer
```

`fs_mcp.py` is a single Python file using only the standard library. It talks to the
viewer on your own computer (`127.0.0.1`) only; nothing is opened to the internet.

## What you need

- Meltonian Viewer, running and logged in
- Python 3.9 or newer ([python.org](https://www.python.org/downloads/); tick
  *Add python.exe to PATH* when installing)
- An app that can use local MCP servers: the **Claude desktop app** or **Claude Code**
  (other MCP clients that run local "stdio" servers work the same way)

## 1. Get the bridge

Download `fs_mcp.py` from this folder of the repository and save it somewhere
permanent, for example:

```
C:\MeltonianBridge\fs_mcp.py
```

## 2. Connect it to Claude

**Claude desktop app.** Open *Settings > Developer > Edit Config*. That opens
`claude_desktop_config.json` (in `%APPDATA%\Claude\`). Add a `firestorm` entry
under `mcpServers`, using your own path, with backslashes doubled:

```json
{
  "mcpServers": {
    "firestorm": {
      "command": "python",
      "args": ["C:\\MeltonianBridge\\fs_mcp.py"]
    }
  }
}
```

If you already have other servers in `mcpServers`, add the `firestorm` entry beside
them. Save, then quit Claude completely (also from the system tray) and start it again.

**Claude Code.** Run:

```
claude mcp add firestorm -- python C:\MeltonianBridge\fs_mcp.py
```

If `python` isn't found, use the full path to `python.exe` instead, for example
`C:\Users\<you>\AppData\Local\Programs\Python\Python313\python.exe`.

## 3. Check it works

Log in with Meltonian Viewer, then ask Claude: *"Check the Firestorm bridge status."*
It should report your viewer version and avatar name. The viewer starts the bridge's
local server at login (setting `MeltonianBridgeAutoStart`).

The bridge must run under the same Windows account as the viewer: the viewer checks
it by asking it to read a one-time code from a file only that account can read.

## Viewer settings

Change these in *Advanced > Show Debug Settings* (Ctrl+Alt+Shift+S).

| Setting | Default | Effect |
| ------- | ------- | ------ |
| `MeltonianBridgeAutoStart` | TRUE | Start the local bridge server at login |
| `MeltonianBridgeChatStream` | TRUE | Let the bridge read local chat |
| `MeltonianBridgeAllowChatSend` | TRUE | Let the bridge say approved text in chat; FALSE makes it read-only |
| `MeltonianBridgeExploreWithoutIDE` | TRUE | *Explore in IDE* shares an object with the bridge instead of opening an editor |
| `ExternalWebsocketSyncLocal` | TRUE | Local connections only. Leave it on |

Optional environment variables for `fs_mcp.py`: `FS_MCP_PORT` (default 9020),
`FS_MCP_HOST` (default 127.0.0.1), `FS_MCP_LOG` (default `fs_mcp.log` next to the script).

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
| `fs_agent_status` | Region, parcel, position, name  |
| `fs_nearby_avatars` | Avatars in range with names and distances  |
| `fs_chat_recent` | Last 500 lines of local chat, including object chat  |
| `fs_chat_wait` | Wait for new local chat, pushed live by the viewer  |
| `fs_chat_send` | Say/whisper/shout/emote as your avatar, only text you've approved  |
| `fs_chat_typing` | Show or clear the typing indicator  |
| `fs_raw_call` | Call any viewer JSON-RPC method directly |
| `fs_disconnect` | Drop the connection |

Objects must be **explored** before their contents can be read or changed.
Use `fs_explore_object`, or Explore in IDE in the viewer.

## Troubleshooting

- **Claude doesn't list the firestorm tools:** check the path in the config, that
  `python` runs from a Command Prompt, and that you restarted Claude fully.
- **Cannot reach the viewer:** the viewer isn't running or logged in, or
  `MeltonianBridgeAutoStart` is off. Editing a script externally or *Explore in IDE*
  also starts it.
- **Could not read the viewer's challenge file:** the bridge is running under a
  different Windows account from the viewer.
- **Log:** `fs_mcp.log` next to `fs_mcp.py`.

## rp-link (older RP Assist server only)

`rp_link.py` is only for people running the original self-hosted RP Assist server.
It relays the viewer's chat to that server and says its posts through the RP titler.
RP Assist inside the viewer doesn't need it. Copy `rp_link.example.json` to
`rp_link.json`, fill in `url` and `secret`, then run `run_rp_link.bat`.
