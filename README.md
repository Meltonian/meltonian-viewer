# Meltonian Viewer

A Second Life viewer for roleplayers, built on [Firestorm](https://www.firestormviewer.org/).
It adds RP tools on top of everything Firestorm already does:

- **RP Assist** follows the scene, shows who has posted and tells you when it's your turn.
  Optionally, Claude drafts posts in your character's voice for you to edit and send.
- **Character Builder** builds a character sheet by hand or with Claude's help.
- **Looks and outfit organizer**: name outfit folders `[Sim] Character - Look` and the
  viewer lists each character's looks per sim, wears the default look when you pick the
  character, and gives you a far better way to sort dozens of outfits.
- **RP chat channels**: `/4` emote as your character, `/3` narrate, `/5 Name:` speak as
  anyone, `/rp on` per sim.
- **Claude bridge** lets Claude read the scene and help with scripts and objects.

**The AI features are optional.** Everything else works without them, and nothing is
sent to an AI service unless you turn it on and add your own API key.

## Download

**[Latest release](https://github.com/Meltonian/meltonian-viewer/releases/latest)** (Windows, 64-bit)

Test builds are listed as *pre-release* on the
[releases page](https://github.com/Meltonian/meltonian-viewer/releases).

The installer isn't code-signed yet, so Windows may show *"Windows protected your PC"*.
Click **More info → Run anyway**. Each release lists the installer's SHA-256 so you can
check the download.

The user guide is on Medium: [Meltonian Viewer: the user guide](https://medium.com/meltonian-viewer-second-life/meltonian-viewer-the-user-guide-22e885cbd968).

What changed in each release: [CHANGELOG.md](CHANGELOG.md).

## Problems and ideas

Report bugs and suggest features on the
[Issues page](https://github.com/Meltonian/meltonian-viewer/issues/new/choose) (a free GitHub
account is needed), or from the viewer with **Roleplay > Report a problem**. Please check the
[open issues](https://github.com/Meltonian/meltonian-viewer/issues) first.

## Not affiliated

Meltonian Viewer is an independent third-party viewer. It is not made, endorsed or
supported by Linden Lab or by The Phoenix Firestorm Project. Please don't ask the
Firestorm support groups for help with it. Second Life is a trademark of Linden Research, Inc.

## Building from source

This repository holds the Meltonian changes only. The build applies them to Firestorm at
the commit pinned in `meltonian/UPSTREAM.txt`.

You need Windows, Visual Studio 2026 with *Desktop development with C++*, Git, CMake,
Python 3.9+, NSIS and Cygwin (with `patch`) in `C:\cygwin64`.

```
git clone https://github.com/Meltonian/meltonian-viewer.git
cd meltonian-viewer
git clone https://github.com/FirestormViewer/phoenix-firestorm.git
git -C phoenix-firestorm checkout <commit from meltonian\UPSTREAM.txt>
git clone https://github.com/FirestormViewer/fs-build-variables.git
python -m venv venv
venv\Scripts\pip install autobuild llsd
build.bat
```

`build.bat` copies `meltonian/src` into the viewer, lays `meltonian/branding/overlay`
over it, runs `meltonian/apply_hooks.py` (small, idempotent edits to Firestorm files),
then configures and builds with autobuild. The installer ends up in
`phoenix-firestorm\build-vc180-64\newview\Release`. (`sync.bat` and the NAS steps are
for the author's own PCs; they're skipped when the NAS isn't there.)

| Folder | What's in it |
|---|---|
| `meltonian/src` | New viewer code and windows (RP Assist, looks, organizer, About, login feed, bridge) |
| `meltonian/apply_hooks.py` | Hooks into existing Firestorm files |
| `meltonian/branding` | Name, water theme, icons, login page |
| `fs-mcp` | Bridge between the viewer and Claude |
| `rpassist` | In-world LSL (titler) |

## Licence

Firestorm is licensed under the GNU LGPL 2.1, and so are the Meltonian changes in this
repository. See `LICENSE`.

Made by Meltonian with Claude, an AI model by Anthropic.
