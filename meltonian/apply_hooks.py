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


# ---------------------------------------------------------------------------
# Branding: "Meltonian Viewer" with the Meltonian Water theme.
# Shown names only; the settings folder, exe and install folder keep their
# internal names so nothing already saved moves.
# ---------------------------------------------------------------------------

# 16. shown name, plus a credit line at the top of Help > About
edit("skins/default/xui/en/strings.xml",
'\t<string name="APP_NAME">Firestorm</string>\n\t<string name="CAPITALIZED_APP_NAME">FIRESTORM</string>\n',
'\t<string name="APP_NAME">Meltonian Viewer</string><!-- FS:Meltonian -->\n\t<string name="CAPITALIZED_APP_NAME">MELTONIAN VIEWER</string>\n',
'<string name="APP_NAME">Meltonian Viewer</string>')
edit("skins/default/xui/en/strings.xml",
"([ADDRESS_SIZE]bit / [SIMD]) ([CHANNEL]) [BUILD_TYPE]\n",
"([ADDRESS_SIZE]bit / [SIMD]) ([CHANNEL]) [BUILD_TYPE]\n"
"Based on Firestorm by The Phoenix Firestorm Project. Meltonian additions: RP Assist, Character Builder, RP chat channels, Claude bridge.\n",
"Meltonian additions:")

# 17. window title: "Meltonian Viewer 7.4.0.12345"
edit("llappviewer.cpp",
"    gWindowTitle = LLVersionInfo::getInstance()->getChannelAndVersion();    // <FS:CR>\n",
"    gWindowTitle = LLVersionInfo::getInstance()->getChannelAndVersion();    // <FS:CR>\n"
"    gWindowTitle = LLTrans::getString(\"APP_NAME\") + \" \" + LLVersionInfo::getInstance()->getVersion(); // <FS:Meltonian>\n",
"getVersion(); // <FS:Meltonian>")

# 18. the Meltonian Water theme in Preferences > Skins, and the default theme
edit("skins/skins.xml",
"        <!-- Thea Brianna's blue theme -->\n",
"        <!-- FS:Meltonian water theme -->\n"
"        <map>\n"
"          <key>name</key>\n"
"          <string>Meltonian Water</string>\n"
"          <key>folder</key>\n"
"          <string>meltonian_water</string>\n"
"        </map>\n"
"        <!-- Thea Brianna's blue theme -->\n",
"meltonian_water")
edit("app_settings/settings.xml",
"      <string>The selected theme for the current skin.</string>\n"
"      <key>Persist</key>\n"
"      <integer>1</integer>\n"
"      <key>Type</key>\n"
"      <string>String</string>\n"
"      <key>Value</key>\n"
"      <string>grey</string>\n",
"      <string>The selected theme for the current skin. [Meltonian default: water]</string>\n"
"      <key>Persist</key>\n"
"      <integer>1</integer>\n"
"      <key>Type</key>\n"
"      <string>String</string>\n"
"      <key>Value</key>\n"
"      <string>meltonian_water</string>\n",
"[Meltonian default: water]")

# 19. installer: Start menu / desktop shortcut and title bar say "Meltonian Viewer"
edit("viewer_manifest.py",
"            substitution_strings['caption'] = self.app_name() + ' ${VERSION}'\n",
"            substitution_strings['caption'] = 'Meltonian Viewer ${VERSION}' # <FS:Meltonian>\n",
"'Meltonian Viewer ${VERSION}'")
edit("viewer_manifest.py",
'            !define SHORTCUT   "%(app_name)s"\n',
'            !define SHORTCUT   "Meltonian Viewer"\n',
'!define SHORTCUT   "Meltonian Viewer"')
edit("installers/windows/installer_template.nsi",
'WriteRegStr SHELL_CONTEXT "${MSUNINSTALL_KEY}" "DisplayName" "$INSTNAME"\n',
'WriteRegStr SHELL_CONTEXT "${MSUNINSTALL_KEY}" "DisplayName" "Meltonian Viewer" ; <FS:Meltonian>\n',
'"DisplayName" "Meltonian Viewer"')


# 20. "Firestorm" mode's preset file forces the grey/orange theme; use the water theme there too
edit("app_settings/settings_firestorm.xml",
"  <key>SkinCurrentTheme</key>\n"
"  <map>\n"
"    <key>Comment</key>\n"
"    <string>The selected theme for the current skin.</string>\n"
"    <key>Persist</key>\n"
"    <integer>1</integer>\n"
"    <key>Type</key>\n"
"    <string>String</string>\n"
"    <key>Value</key>\n"
"    <string>grey</string>\n",
"  <key>SkinCurrentTheme</key>\n"
"  <map>\n"
"    <key>Comment</key>\n"
"    <string>The selected theme for the current skin. [Meltonian default: water]</string>\n"
"    <key>Persist</key>\n"
"    <integer>1</integer>\n"
"    <key>Type</key>\n"
"    <string>String</string>\n"
"    <key>Value</key>\n"
"    <string>meltonian_water</string>\n",
"[Meltonian default: water]")

# 21. local Meltonian login page instead of Firestorm's web page (MeltonianLoginPage = FALSE restores theirs)
edit("fspanellogin.cpp",
"void FSPanelLogin::loadLoginPage()\n{\n    if (!sInstance) return;\n",
"void FSPanelLogin::loadLoginPage()\n{\n    if (!sInstance) return;\n"
"\n"
"    // <FS:Meltonian> our own login page, shipped in skins/default/html/meltonian/login/\n"
"    if (gSavedSettings.getBOOL(\"MeltonianLoginPage\"))\n"
"    {\n"
"        const std::string& d = gDirUtilp->getDirDelimiter();\n"
"        std::string page = gDirUtilp->getDefaultSkinDir() + d + \"html\" + d + \"meltonian\" + d + \"login\" + d + \"index.html\";\n"
"        if (LLFile::isfile(page))\n"
"        {\n"
"            LLSD q;\n"
"            q[\"version\"] = llformat(\"%s (%d)\", LLVersionInfo::getInstance()->getShortVersion().c_str(), LLVersionInfo::getInstance()->getBuild());\n"
"            q[\"grid\"] = LLGridManager::getInstance()->getGridId();\n"
"            std::string url = \"file:///\" + page + LLURI::mapToQueryString(q);\n"
"            LLMediaCtrl* web_browser = sInstance->getChild<LLMediaCtrl>(\"login_html\");\n"
"            if (web_browser->getCurrentNavUrl() != url)\n"
"            {\n"
"                web_browser->navigateTo(url, HTTP_CONTENT_TEXT_HTML);\n"
"            }\n"
"            return;\n"
"        }\n"
"    }\n"
"    // </FS:Meltonian>\n",
"MeltonianLoginPage")
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
setting("MeltonianLoginPage", "Boolean", 1, "[Meltonian] Show the Meltonian Viewer login page instead of Firestorm's web page.")
+ "    <key>MeltonianBridgeAutoStart</key>\n",
"<key>MeltonianLoginPage</key>")


# 22. Help > About Meltonian (writing, books, shop and support links)
edit("CMakeLists.txt",
"    fsfloaterrpassist.cpp\n",
"    fsfloaterrpassist.cpp\n    fsfloatermeltonianabout.cpp\n",
"fsfloatermeltonianabout.cpp")
edit("CMakeLists.txt",
"    fsfloaterrpassist.h\n",
"    fsfloaterrpassist.h\n    fsfloatermeltonianabout.h\n",
"fsfloatermeltonianabout.h")
edit("llviewerfloaterreg.cpp",
'#include "fsfloaterrpassist.h" // <FS:Meltonian>\n',
'#include "fsfloaterrpassist.h" // <FS:Meltonian>\n#include "fsfloatermeltonianabout.h" // <FS:Meltonian>\n',
'#include "fsfloatermeltonianabout.h"')
edit("llviewerfloaterreg.cpp",
'    LLFloaterReg::add("fs_rpassist", "floater_fs_rpassist.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRPAssist>); // <FS:Meltonian>\n',
'    LLFloaterReg::add("fs_rpassist", "floater_fs_rpassist.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRPAssist>); // <FS:Meltonian>\n'
'    LLFloaterReg::add("fs_meltonian_about", "floater_fs_meltonian_about.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterMeltonianAbout>); // <FS:Meltonian>\n',
'"fs_meltonian_about"')
edit("skins/default/xui/en/menu_viewer.xml",
"""         name="About Second Life">
            <menu_item_call.on_click
             function="Floater.Show"
             parameter="sl_about" />
        </menu_item_call>
""",
"""         name="About Second Life">
            <menu_item_call.on_click
             function="Floater.Show"
             parameter="sl_about" />
        </menu_item_call>
        <!-- FS:Meltonian -->
        <menu_item_call
         label="About Meltonian"
         name="About Meltonian">
            <menu_item_call.on_click
             function="Floater.Show"
             parameter="fs_meltonian_about" />
        </menu_item_call>
""",
'name="About Meltonian"')


# 23. About Meltonian Viewer: AI credit and "AI is optional" under the Meltonian additions line
edit("skins/default/xui/en/strings.xml",
"Meltonian additions: RP Assist, Character Builder, RP chat channels, Claude bridge.\n",
"Meltonian additions: RP Assist, Character Builder, RP chat channels, Claude bridge.\n"
"Made by Meltonian with Claude, an AI model by Anthropic. AI can make mistakes, and the AI features are optional: see Help, About Meltonian.\n",
"the AI features are optional")


# 24. login page: "New from The Meltonian" (latest Substack, Medium and Etsy posts)
edit("fspanellogin.cpp",
'#include "fspanellogin.h"\n',
'#include "fspanellogin.h"\n#include "fsmeltonianfeed.h" // <FS:Meltonian>\n',
'#include "fsmeltonianfeed.h"')
edit("fspanellogin.cpp",
'            std::string url = "file:///" + page + LLURI::mapToQueryString(q);\n',
'            q["feed"] = FSMeltonianFeed::stamp();\n'
'            std::string url = "file:///" + FSMeltonianFeed::loginPage(page) + LLURI::mapToQueryString(q);\n',
"FSMeltonianFeed::loginPage")
edit("CMakeLists.txt",
"    fsfloatermeltonianabout.cpp\n",
"    fsfloatermeltonianabout.cpp\n    fsmeltonianfeed.cpp\n",
"fsmeltonianfeed.cpp")
edit("CMakeLists.txt",
"    fsfloatermeltonianabout.h\n",
"    fsfloatermeltonianabout.h\n    fsmeltonianfeed.h\n",
"fsmeltonianfeed.h")

# 25. chat bar length counter (size and how many lines a post will go out as)
edit("fsnearbychathub.cpp",
"void FSNearbyChat::handleChatBarKeystroke(LLUICtrl* source, S32 channel /* = 0 */)\n{\n",
"void FSNearbyChat::handleChatBarKeystroke(LLUICtrl* source, S32 channel /* = 0 */)\n{\n"
"    FSRPAssist::onChatBarKeystroke(source); // <FS:Meltonian> post length counter\n",
"FSRPAssist::onChatBarKeystroke")

# 26. settings for the above
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
setting("RPAssistLengthCounter", "Boolean", 1, "[Meltonian] Show a post length counter on the chat bar while RP is on, or for long posts.")
+ setting("RPAssistNumberParts", "Boolean", 0, "[Meltonian] Number the lines of a post split over several chat lines: (1/3), (2/3)...")
+ setting("MeltonianLoginFeed", "Boolean", 1, "[Meltonian] Show the latest Substack, Medium and Etsy posts on the login page.")
+ "    <key>MeltonianBridgeAutoStart</key>\n",
"RPAssistLengthCounter")


# 27. character looks and the outfit organizer
edit("CMakeLists.txt",
"    fsmeltonianfeed.cpp\n",
"    fsmeltonianfeed.cpp\n    fsrplooks.cpp\n    fsfloateroutfits.cpp\n",
"fsrplooks.cpp")
edit("CMakeLists.txt",
"    fsmeltonianfeed.h\n",
"    fsmeltonianfeed.h\n    fsrplooks.h\n    fsfloateroutfits.h\n",
"fsrplooks.h")
edit("llviewerfloaterreg.cpp",
'#include "fsfloatermeltonianabout.h" // <FS:Meltonian>\n',
'#include "fsfloatermeltonianabout.h" // <FS:Meltonian>\n#include "fsfloateroutfits.h" // <FS:Meltonian>\n',
'#include "fsfloateroutfits.h"')
edit("llviewerfloaterreg.cpp",
'    LLFloaterReg::add("fs_meltonian_about", "floater_fs_meltonian_about.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterMeltonianAbout>); // <FS:Meltonian>\n',
'    LLFloaterReg::add("fs_meltonian_about", "floater_fs_meltonian_about.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterMeltonianAbout>); // <FS:Meltonian>\n'
'    LLFloaterReg::add("fs_outfits", "floater_fs_outfits.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterOutfits>); // <FS:Meltonian>\n',
'"fs_outfits"')
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
setting("RPAssistKeepWorn", "String", "titler", "[Meltonian] Comma-separated words: attachments whose names contain one stay on when you change into a full look.")
+ setting("RPAssistKeepHUDs", "Boolean", 1, "[Meltonian] Keep HUD attachments on when you change into a full look.")
+ setting("RPAssistWearDefaultLook", "Boolean", 1, "[Meltonian] Put on a character's default look when you pick the character.")
+ "    <key>MeltonianBridgeAutoStart</key>\n",
"RPAssistKeepWorn")

MENU_XML = '    <!-- FS:Meltonian Roleplay menu -->\n    <menu\n     create_jump_keys="true"\n     label="Roleplay"\n     name="Meltonian Roleplay"\n     tear_off="true"\n     visible="true">\n        <menu_item_check\n         label="RP Assist"\n         name="RP Assist">\n            <menu_item_check.on_check\n             function="Floater.Visible"\n             parameter="fs_rpassist" />\n            <menu_item_check.on_click\n             function="Floater.ToggleOrBringToFront"\n             parameter="fs_rpassist" />\n        </menu_item_check>\n        <menu_item_separator/>\n        <menu_item_call\n         label="Scene"\n         name="RP Scene">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="scene_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Draft a post"\n         name="RP Draftapost">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="draft_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Highlights"\n         name="RP Highlights">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="highlights_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Characters"\n         name="RP Characters">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="characters_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Character Builder"\n         name="RP CharacterBuilder">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="builder_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Character application"\n         name="RP CharacterApplication">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="application_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Looks"\n         name="RP Looks">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="looks_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Lore sources"\n         name="RP Loresources">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="sources_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="Outfit organizer"\n         name="RP Outfit organizer">\n            <menu_item_call.on_click\n             function="Floater.ShowOrBringToFront"\n             parameter="fs_outfits" />\n        </menu_item_call>\n        <menu_item_check\n         label="RP pop-out window"\n         name="RP Pop window">\n            <menu_item_check.on_check\n             function="Floater.Visible"\n             parameter="fs_rp_pop" />\n            <menu_item_check.on_click\n             function="Floater.ToggleOrBringToFront"\n             parameter="fs_rp_pop" />\n        </menu_item_check>\n        <menu_item_separator/>\n        <menu_item_check\n         label="RP in this region"\n         name="RP Here">\n            <menu_item_check.on_check\n             function="Meltonian.RPCheck"\n             parameter="here" />\n            <menu_item_check.on_click\n             function="Meltonian.RPToggle"\n             parameter="here" />\n        </menu_item_check>\n        <menu_item_check\n         label="Test mode (practise solo)"\n         name="RP Test mode">\n            <menu_item_check.on_check\n             function="Meltonian.RPCheck"\n             parameter="test" />\n            <menu_item_check.on_click\n             function="Meltonian.RPToggle"\n             parameter="test" />\n        </menu_item_check>\n        <menu_item_separator/>\n        <menu_item_call\n         label="RP Assist settings"\n         name="RP Settings">\n            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="settings_tab" />\n        </menu_item_call>\n        <menu_item_call\n         label="User guide"\n         name="RP User guide">\n            <menu_item_call.on_click\n             function="Meltonian.OpenURL"\n             parameter="https://medium.com/meltonian-viewer-second-life/meltonian-viewer-the-user-guide-22e885cbd968" />\n        </menu_item_call>\n        <menu_item_call\n         label="Get the RP Titler (Folklorica)"\n         name="RP Get titler">\n            <menu_item_call.on_click\n             function="Meltonian.OpenURL"\n             parameter="https://marketplace.secondlife.com/stores/156008" />\n        </menu_item_call>\n        <menu_item_call\n         label="Check for updates"\n         name="RP Updates">\n            <menu_item_call.on_click\n             function="Meltonian.OpenURL"\n             parameter="https://github.com/Meltonian/meltonian-viewer/releases" />\n        </menu_item_call>\n        <menu_item_call\n         label="Report a problem"\n         name="RP Report problem">\n            <menu_item_call.on_click\n             function="Meltonian.OpenURL"\n             parameter="https://github.com/Meltonian/meltonian-viewer/issues/new/choose" />\n        </menu_item_call>\n        <menu_item_call\n         label="About Meltonian"\n         name="RP About Meltonian">\n            <menu_item_call.on_click\n             function="Floater.Show"\n             parameter="fs_meltonian_about" />\n        </menu_item_call>\n    </menu>\n\n    <!-- Help Menu -->\n'

# 28. Roleplay menu (before Help): RP Assist and its tabs, outfit organizer, RP toggles, links
edit("llviewermenu.cpp",
'#include "llviewermenu.h"\n',
'#include "llviewermenu.h"\n#include "fsfloaterrpassist.h" // <FS:Meltonian>\n',
'#include "fsfloaterrpassist.h"')
edit("llviewermenu.cpp",
"    register_agent_ui_callbacks();\n",
"    register_agent_ui_callbacks();\n    FSFloaterRPAssist::registerMenuCallbacks(); // <FS:Meltonian>\n",
"FSFloaterRPAssist::registerMenuCallbacks")
edit("skins/default/xui/en/menu_viewer.xml",
"    <!-- Help Menu -->\n",
MENU_XML,
'name="Meltonian Roleplay"')

# 29. AI service choice for RP Assist: Anthropic, OpenAI, Gemini, OpenRouter or an OpenAI-compatible server
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
setting("RPAssistProvider", "String", "anthropic", "[Meltonian] AI service for RP Assist: anthropic, openai, gemini, openrouter or custom.")
+ setting("RPAssistModelOpenAI", "String", "gpt-6.2-sol", "[Meltonian] OpenAI model used by RP Assist.")
+ setting("RPAssistModelGemini", "String", "gemini-3.8-flash", "[Meltonian] Gemini model used by RP Assist.")
+ setting("RPAssistModelOpenRouter", "String", "openrouter/auto", "[Meltonian] OpenRouter model used by RP Assist.")
+ setting("RPAssistModelCustom", "String", "", "[Meltonian] Model name on your OpenAI-compatible server (Ollama, LM Studio...).")
+ setting("RPAssistCustomURL", "String", "http://localhost:11434/v1", "[Meltonian] Address of an OpenAI-compatible AI server for RP Assist.")
+ "    <key>MeltonianBridgeAutoStart</key>\n",
"RPAssistProvider")

# 30. tooltips for the Meltonian windows: their own delay, kept up while the cursor stays on a control
edit("CMakeLists.txt",
"    fsmeltonianfeed.cpp\n",
"    fsmeltonianfeed.cpp\n    fsmeltoniantips.cpp\n",
"fsmeltoniantips.cpp")
edit("CMakeLists.txt",
"    fsmeltonianfeed.h\n",
"    fsmeltonianfeed.h\n    fsmeltoniantips.h\n",
"fsmeltoniantips.h")
edit("app_settings/settings.xml",
"    <key>MeltonianBridgeAutoStart</key>\n",
setting("MeltonianShowTooltips", "Boolean", 1, "[Meltonian] Show tooltips in RP Assist, the outfit organizer and About Meltonian.")
+ setting("MeltonianTooltipDelay", "F32", 1.5, "[Meltonian] Seconds the cursor must rest on a control in the Meltonian windows before its tooltip appears.")
+ "    <key>MeltonianBridgeAutoStart</key>\n",
"MeltonianShowTooltips")

# 31. character applications: sim templates, checklist, .docx and Discord export
edit("CMakeLists.txt",
"    fsmeltoniantips.cpp\n",
"    fsmeltoniantips.cpp\n    fsrpapplication.cpp\n",
"fsrpapplication.cpp")
edit("CMakeLists.txt",
"    fsmeltoniantips.h\n",
"    fsmeltoniantips.h\n    fsrpapplication.h\n",
"fsrpapplication.h")
edit("skins/default/xui/en/menu_viewer.xml",
'             parameter="builder_tab" />\n        </menu_item_call>\n',
'             parameter="builder_tab" />\n        </menu_item_call>\n'
'        <menu_item_call\n         label="Character application"\n         name="RP CharacterApplication">\n'
'            <menu_item_call.on_click\n             function="Meltonian.RPAssistTab"\n             parameter="application_tab" />\n'
'        </menu_item_call>\n',
"RP CharacterApplication")

# 32. Help > About: the up-to-date list of Meltonian additions
edit("skins/default/xui/en/strings.xml",
"Meltonian additions: RP Assist, Character Builder, RP chat channels, Claude bridge.\n",
"Meltonian additions: RP Assist (scene log, turn alerts, drafting, Character Builder, character applications, looks), outfit organizer, Roleplay menu, RP chat channels and titler, theme and login page, Claude bridge. AI is optional: Anthropic, OpenAI, Gemini, OpenRouter or a local model.\n",
"character applications, looks")

# 33. Help > About: where to get help with Meltonian Viewer (the Medium guide, GitHub issues)
edit("skins/default/xui/en/floater_about.xml",
'        height="30"\n        layout="topleft"\n        left="11"\n        name="support_intro"\n        top="16"\n        width="434"\n        wrap="true">\n'
'For the latest information about Firestorm, visit \nhttps://www.firestormviewer.org\n'
'      </text>\n      <text_editor\n        parse_urls="true"\n        follows="top|left"\n        font="SansSerif"\n        height="468"\n',
'        height="78"\n        layout="topleft"\n        left="11"\n        name="support_intro"\n        top="16"\n        width="470"\n        wrap="true">\n'
'Help with Meltonian Viewer (user guide, character applications, roadmap):\n'
'https://medium.com/meltonian-viewer-second-life\n'
'Report a problem: https://github.com/Meltonian/meltonian-viewer/issues\n'
'Firestorm, which this viewer is based on: https://www.firestormviewer.org\n'
'      </text>\n      <text_editor\n        parse_urls="true"\n        follows="top|left"\n        font="SansSerif"\n        height="420"\n',
"Help with Meltonian Viewer")

# 34. a small pop-out window with RP Assist's Scene, Post and Highlights as tabs
edit("CMakeLists.txt",
"    fsrpapplication.cpp\n",
"    fsrpapplication.cpp\n    fsfloaterrppop.cpp\n",
"fsfloaterrppop.cpp")
edit("CMakeLists.txt",
"    fsrpapplication.h\n",
"    fsrpapplication.h\n    fsfloaterrppop.h\n",
"fsfloaterrppop.h")
edit("llviewerfloaterreg.cpp",
'#include "fsfloateroutfits.h" // <FS:Meltonian>\n',
'#include "fsfloateroutfits.h" // <FS:Meltonian>\n#include "fsfloaterrppop.h" // <FS:Meltonian>\n',
'#include "fsfloaterrppop.h"')
# a tree built with the first version (three separate pop-out windows) has their lines: take them out
for rel, old in (
    ("llviewerfloaterreg.cpp", '    LLFloaterReg::add("fs_rp_pop_scene", "floater_fs_rp_pop_scene.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRPPop>); // <FS:Meltonian>\n'
                               '    LLFloaterReg::add("fs_rp_pop_draft", "floater_fs_rp_pop_draft.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRPPop>); // <FS:Meltonian>\n'
                               '    LLFloaterReg::add("fs_rp_pop_highlights", "floater_fs_rp_pop_highlights.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRPPop>); // <FS:Meltonian>\n'),
    ("skins/default/xui/en/menu_viewer.xml", '        <menu_item_call\n         label="Pop-out: scene"\n         name="RP Pop scene">\n            <menu_item_call.on_click\n             function="Floater.ToggleOrBringToFront"\n             parameter="fs_rp_pop_scene" />\n        </menu_item_call>\n        <menu_item_call\n         label="Pop-out: post"\n         name="RP Pop draft">\n            <menu_item_call.on_click\n             function="Floater.ToggleOrBringToFront"\n             parameter="fs_rp_pop_draft" />\n        </menu_item_call>\n        <menu_item_call\n         label="Pop-out: highlights"\n         name="RP Pop highlights">\n            <menu_item_call.on_click\n             function="Floater.ToggleOrBringToFront"\n             parameter="fs_rp_pop_highlights" />\n        </menu_item_call>\n'),
):
    p = nv / rel
    raw = p.read_bytes().decode("utf-8")
    for nl in ("\n", "\r\n"):
        o = old.replace("\n", nl)
        if o in raw:
            p.write_bytes(raw.replace(o, "").encode("utf-8"))
            changed.append(rel)
            print(f"ok    {rel}: removed the old pop-out entries")
            break
for f in ("floater_fs_rp_pop_scene.xml", "floater_fs_rp_pop_draft.xml", "floater_fs_rp_pop_highlights.xml"):
    old_xml = nv / "skins/default/xui/en" / f
    if old_xml.exists():
        old_xml.unlink()
edit("llviewerfloaterreg.cpp",
'    LLFloaterReg::add("fs_outfits", "floater_fs_outfits.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterOutfits>); // <FS:Meltonian>\n',
'    LLFloaterReg::add("fs_outfits", "floater_fs_outfits.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterOutfits>); // <FS:Meltonian>\n'
'    LLFloaterReg::add("fs_rp_pop", "floater_fs_rp_pop.xml", (LLFloaterBuildFunc)&LLFloaterReg::build<FSFloaterRPPop>); // <FS:Meltonian>\n',
'"fs_rp_pop"')
edit("skins/default/xui/en/menu_viewer.xml",
'             parameter="fs_outfits" />\n        </menu_item_call>\n',
'             parameter="fs_outfits" />\n        </menu_item_call>\n        <menu_item_check\n         label="RP pop-out window"\n         name="RP Pop window">\n            <menu_item_check.on_check\n             function="Floater.Visible"\n             parameter="fs_rp_pop" />\n            <menu_item_check.on_click\n             function="Floater.ToggleOrBringToFront"\n             parameter="fs_rp_pop" />\n        </menu_item_check>\n',
'name="RP Pop window"')

# 35. Roleplay > Report a problem opens GitHub's form chooser (bug report or idea), not the issue list
edit("skins/default/xui/en/menu_viewer.xml",
'             parameter="https://github.com/Meltonian/meltonian-viewer/issues" />\n',
'             parameter="https://github.com/Meltonian/meltonian-viewer/issues/new/choose" />\n',
"meltonian-viewer/issues/new/choose")

print("changed:", changed or "nothing")
