#!/usr/bin/env python3
"""Apply the Meltonian bridge hooks to upstream Firestorm files.

Idempotent: every edit is tagged <FS:Meltonian> and skipped if already present.
Usage: python3 apply_hooks.py <path-to-phoenix-firestorm>
"""
import sys, pathlib

root = pathlib.Path(sys.argv[1])
nv = root / "indra" / "newview"
TAG = "FS:Meltonian"
changed = []


def edit(rel, anchor, replacement, marker, count=1):
    """Replace anchor (written with \\n) in the file, matching its own line endings; leave the rest untouched."""
    p = nv / rel
    raw = p.read_bytes().decode("utf-8")
    if marker in raw:
        print(f"skip  {rel}: already has {marker!r}")
        return
    for nl in ("\n", "\r\n"):
        a = anchor.replace("\n", nl)
        if raw.count(a) == count:
            raw = raw.replace(a, replacement.replace("\n", nl), 1)
            p.write_bytes(raw.encode("utf-8"))
            changed.append(rel)
            print(f"ok    {rel}")
            return
    found = max(raw.count(anchor), raw.count(anchor.replace("\n", "\r\n")))
    sys.exit(f"FAIL  {rel}: anchor found {found} times (expected {count}):\n{anchor}")


# 1. llscripteditorws.h: public extension hooks
edit("llscripteditorws.h",
"""    static bool isEnabled();
    static bool isTightIntegration();
""",
"""    static bool isEnabled();
    static bool isTightIntegration();

    // <FS:Meltonian> Extension hooks used by fsmeltonianbridge.cpp
    void registerExtensionCommand(const std::string& command, const std::string& description,
                                  const LLSD& params, std::function<LLSD(U32, const LLSD&)> handler)
    {
        registerCommand({ command, description, params }, std::move(handler));
    }
    void notifyAllClients(const std::string& method, const LLSD& params) const { notifyAll(method, params); }
    // </FS:Meltonian>
""", "registerExtensionCommand")

# 2. llscripteditorws.cpp: include + register commands at the end of the constructor
edit("llscripteditorws.cpp",
'#include "llscripteditorws.h"\n',
'#include "llscripteditorws.h"\n#include "fsmeltonianbridge.h" // <FS:Meltonian>\n',
'#include "fsmeltonianbridge.h"')
edit("llscripteditorws.cpp",
"""            return this->handleObjectScriptRecompileAll(connection_id, p);
        });
}
""",
"""            return this->handleObjectScriptRecompileAll(connection_id, p);
        });

    FSMeltonianBridge::registerCommands(*this); // <FS:Meltonian>
}
""", "FSMeltonianBridge::registerCommands")

# 3. llstartup.cpp: start the bridge once logged in
edit("llstartup.cpp",
'#include "growlmanager.h"\n',
'#include "growlmanager.h"\n#include "fsmeltonianbridge.h" // <FS:Meltonian>\n',
'#include "fsmeltonianbridge.h"')
edit("llstartup.cpp",
"""        LLStartUp::setStartupState( STATE_STARTED );
        do_startup_frame();
""",
"""        LLStartUp::setStartupState( STATE_STARTED );
        do_startup_frame();

        // <FS:Meltonian> MCP bridge: start the JSON-RPC server and the local chat stream
        FSMeltonianBridge::onLoginComplete();
        // </FS:Meltonian>
""", "FSMeltonianBridge::onLoginComplete")

# 4. llpanelcontents.cpp: Explore in IDE publishes even with no client connected
edit("llpanelcontents.cpp",
'#include "llfloaterperms.h"\n',
'#include "llfloaterperms.h"\n#include "fsmeltonianbridge.h" // <FS:Meltonian>\n',
'#include "fsmeltonianbridge.h"')
edit("llpanelcontents.cpp",
"    if (server->getConnectionCount())\n",
"    if (server->getConnectionCount() || FSMeltonianBridge::exploreWithoutIDE()) // <FS:Meltonian>\n",
"FSMeltonianBridge::exploreWithoutIDE")

# 5. CMakeLists.txt: build the new files
edit("CMakeLists.txt",
"    fsprimfeedauth.cpp\n    exogroupmutelist.cpp\n",
"    fsmeltonianbridge.cpp\n    fsprimfeedauth.cpp\n    exogroupmutelist.cpp\n",
"fsmeltonianbridge.cpp")
edit("CMakeLists.txt",
"    fsprimfeedauth.h\n",
"    fsmeltonianbridge.h\n    fsprimfeedauth.h\n",
"fsmeltonianbridge.h", count=2)  # upstream lists fsprimfeedauth.h twice; insert before the first

# 6. settings.xml: the four bridge settings, next to the external-editor ones
SETTING = """    <key>{name}</key>
    <map>
        <key>Comment</key>
        <string>{comment}</string>
        <key>Persist</key>
        <integer>1</integer>
        <key>Type</key>
        <string>Boolean</string>
        <key>Value</key>
        <integer>1</integer>
    </map>
"""
settings = "".join(SETTING.format(name=n, comment=c) for n, c in [
    ("MeltonianBridgeAutoStart", "[Meltonian] Start the external-editor JSON-RPC server at login so the MCP bridge can connect."),
    ("MeltonianBridgeExploreWithoutIDE", "[Meltonian] Explore in IDE publishes the object to connected clients instead of launching VS Code."),
    ("MeltonianBridgeChatStream", "[Meltonian] Send local chat to connected JSON-RPC clients as meltonian.chat notifications."),
    ("MeltonianBridgeAllowChatSend", "[Meltonian] Allow connected JSON-RPC clients to send local chat (viewer.chat.send)."),
])
anchor = """    <key>ExternalWebsocketForwardDebug</key>
    <map>
        <key>Comment</key>
        <string>Forward messages and runtime errors for a script to JSONRPC client.</string>
        <key>Persist</key>
        <integer>1</integer>
        <key>Type</key>
        <string>Boolean</string>
        <key>Value</key>
        <integer>1</integer>
    </map>
"""
edit("app_settings/settings.xml", anchor, anchor + settings, "MeltonianBridgeAutoStart")


# ---------------------------------------------------------------- RP Assist window
# 7. floater registration
edit("llviewerfloaterreg.cpp",
'#include "fsfloaterradar.h"\n',
'#include "fsfloaterradar.h"\n#include "fsfloaterrpassist.h" // <FS:Meltonian>\n',
'#include "fsfloaterrpassist.h"')
edit("llviewerfloaterreg.cpp",
'    LLFloaterReg::add("fs_radar", "floater_fs_radar.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRadar>);\n',
'    LLFloaterReg::add("fs_radar", "floater_fs_radar.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRadar>);\n'
'    LLFloaterReg::add("fs_rpassist", "floater_fs_rpassist.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRPAssist>); // <FS:Meltonian>\n',
'"fs_rpassist"')

# 8. toolbar button
edit("app_settings/commands.xml",
"""  <command name="radar"
           available_in_toybox="true"
           icon="radar"
           label_ref="Command_Radar_Label"
           tooltip_ref="Command_Radar_Tooltip"
           execute_function="Floater.Toggle"
           execute_parameters="fs_radar"
           is_running_function="Floater.IsOpen"
           is_running_parameters="fs_radar"
           />
""",
"""  <command name="radar"
           available_in_toybox="true"
           icon="radar"
           label_ref="Command_Radar_Label"
           tooltip_ref="Command_Radar_Tooltip"
           execute_function="Floater.Toggle"
           execute_parameters="fs_radar"
           is_running_function="Floater.IsOpen"
           is_running_parameters="fs_radar"
           />
  <!-- <FS:Meltonian> RP Assist -->
  <command name="rpassist"
           available_in_toybox="true"
           icon="Command_Chat_Icon"
           label_ref="Command_RPAssist_Label"
           tooltip_ref="Command_RPAssist_Tooltip"
           execute_function="Floater.ToggleOrBringToFront"
           execute_parameters="fs_rpassist"
           is_running_function="Floater.IsOpen"
           is_running_parameters="fs_rpassist"
           />
""", 'name="rpassist"')
edit("skins/default/xui/en/strings.xml",
'  <string name="Command_Radar_Label">Radar</string>\n',
'  <string name="Command_Radar_Label">Radar</string>\n  <string name="Command_RPAssist_Label">RP Assist</string>\n',
'Command_RPAssist_Label')
edit("skins/default/xui/en/strings.xml",
'  <string name="Command_Radar_Tooltip">Opens the radar for nearby avatars</string>\n',
'  <string name="Command_Radar_Tooltip">Opens the radar for nearby avatars</string>\n'
'  <string name="Command_RPAssist_Tooltip">RP Assist: follow the scene, get turn alerts and draft posts with Claude</string>\n',
'Command_RPAssist_Tooltip')

# 9. build the new files
edit("CMakeLists.txt",
"    fsfloaterradar.cpp\n",
"    fsfloaterradar.cpp\n    fsfloaterrpassist.cpp\n    fsrpassist.cpp\n",
"fsfloaterrpassist.cpp")
edit("CMakeLists.txt",
"    fsfloaterradar.h\n",
"    fsfloaterradar.h\n    fsfloaterrpassist.h\n    fsrpassist.h\n",
"fsfloaterrpassist.h")

# 10. RP Assist settings
def setting(name, typ, value, comment):
    tag = {"Boolean": "integer", "S32": "integer", "F32": "real", "String": "string"}[typ]
    return f"""    <key>{name}</key>
    <map>
        <key>Comment</key>
        <string>{comment}</string>
        <key>Persist</key>
        <integer>1</integer>
        <key>Type</key>
        <string>{typ}</string>
        <key>Value</key>
        <{tag}>{value}</{tag}>
    </map>
"""
rp_settings = "".join([
    setting("RPAssistEnabled", "Boolean", 1, "[Meltonian] RP Assist follows local chat and keeps its chat log."),
    setting("RPAssistModel", "String", "claude-sonnet-5-5", "[Meltonian] Claude model used by RP Assist."),
    setting("RPAssistMaxTokens", "S32", 2000, "[Meltonian] Maximum tokens for RP Assist drafts."),
    setting("RPAssistPostVia", "String", "titler", "[Meltonian] RP Assist sends posts via the RP titler (titler) or as your avatar (avatar)."),
    setting("RPAssistTypingIndicator", "Boolean", 1, "[Meltonian] Show the typing indicator while drafting in RP Assist."),
    setting("RPAssistTitlerSync", "Boolean", 1, "[Meltonian] Keep the RP titler in sync with the RP Assist character."),
    setting("RPAssistAlertSound", "Boolean", 1, "[Meltonian] Play a sound on RP Assist turn alerts."),
    setting("RPAssistNewSceneOnRegionChange", "Boolean", 1, "[Meltonian] Start a new RP Assist scene on region change."),
    setting("RPAssistTestAutoReply", "Boolean", 1, "[Meltonian] In RP Assist test mode, partners reply after each of your posts."),
    setting("RPAssistTestShowInChat", "Boolean", 1, "[Meltonian] Show automatic RP Assist test replies in your nearby chat."),
    setting("RPAssistMaxDistance", "F32", 30.0, "[Meltonian] RP Assist ignores speakers farther than this (metres, 0 = no limit)."),
    setting("RPAssistRetentionDays", "S32", 14, "[Meltonian] Days of RP Assist chat log to keep."),
])
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
rp_settings + "    <key>MeltonianBridgeAutoStart</key>\n",
"RPAssistEnabled")


# 11. RP chatter channels in the chat bar (/4 emote as character, /3 narrate, /5 NPC)
edit("fsnearbychathub.cpp",
'#include "fsnearbychathub.h"\n',
'#include "fsnearbychathub.h"\n#include "fsrpassist.h" // <FS:Meltonian>\n',
'#include "fsrpassist.h"')
edit("fsnearbychathub.cpp",
"        if (!utf8_revised_text.empty() && cmd_line_chat(utf8_revised_text, type))\n",
"        // <FS:Meltonian> RP chatter: /4 emote as your RP Assist character, /3 narrate, /5 Name: speak as anyone\n"
"        if (FSRPAssist::interceptChatBar(utf8_revised_text))\n"
"        {\n"
"            gAgent.stopTyping();\n"
"            return;\n"
"        }\n"
"        // </FS:Meltonian>\n"
"        if (!utf8_revised_text.empty() && cmd_line_chat(utf8_revised_text, type))\n",
"FSRPAssist::interceptChatBar")
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
setting("RPAssistChatterEnabled", "Boolean", 1, "[Meltonian] Chat bar RP channels: emote as your character, narrate, speak as named characters (via RP titler v2).")
+ setting("RPAssistEmoteChannel", "S32", 4, "[Meltonian] Chat bar channel to emote as your RP Assist character.")
+ setting("RPAssistNarrateChannel", "S32", 3, "[Meltonian] Chat bar channel for scene narration with no name.")
+ setting("RPAssistNpcChannel", "S32", 5, "[Meltonian] Chat bar channel to speak as a named character: /5 Name: text.")
+ "    <key>MeltonianBridgeAutoStart</key>\n",
"RPAssistChatterEnabled")


# 12. quiet login auto-start (no "server started" toast)
edit("llscripteditorws.cpp",
'        LLNotificationsUtil::add("ExternalEditorServerStarted", args);\n',
'        if (!FSMeltonianBridge::quietServerStart()) // <FS:Meltonian> no toast for the login auto-start\n'
'            LLNotificationsUtil::add("ExternalEditorServerStarted", args);\n',
"FSMeltonianBridge::quietServerStart")

# 13. installer: no AVX2-download prompt (there's no download page for a self-built viewer)
edit("installers/windows/installer_template.nsi",
"${Else}\n  Call CheckCPUFlagsAVX2_Prompt\n${EndIf}\n",
"${Else}\n  ; <FS:Meltonian> no AVX2 download prompt for self-built viewers\n${EndIf}\n",
"no AVX2 download prompt")

# 14. nearby chat: a colour per RP speaker
edit("llviewerchat.cpp",
'#include "lggcontactsets.h"\n',
'#include "lggcontactsets.h"\n#include "fsrpassist.h" // <FS:Meltonian>\n',
'#include "fsrpassist.h"')
edit("llviewerchat.cpp",
"        // <FS:KC> Keyword alerts\n",
"        FSRPAssist::colorizeChat(chat, r_color); // <FS:Meltonian> a colour per RP speaker\n\n        // <FS:KC> Keyword alerts\n",
"FSRPAssist::colorizeChat")

# 15. settings for the above
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
setting("RPAssistOpenOnAlert", "Boolean", 1, "[Meltonian] Bring the RP Assist window to the front on a turn alert.")
+ setting("RPAssistSpeakerColors", "Boolean", 1, "[Meltonian] A colour per speaker in the RP Assist window.")
+ setting("RPAssistColorNearbyChat", "Boolean", 1, "[Meltonian] A colour per speaker in nearby chat while an RP Assist character is active.")
+ setting("RPAssistExportOOC", "Boolean", 0, "[Meltonian] Include OOC lines in RP Assist scene exports.")
+ "    <key>MeltonianBridgeAutoStart</key>\n",
"RPAssistOpenOnAlert")

print("changed:", changed or "nothing")
