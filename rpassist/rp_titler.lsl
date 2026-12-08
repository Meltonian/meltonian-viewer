// RP Titler v2  -  {f} Folklorica, by Meltonian
// Free. Part of Meltonian Viewer's RP tools, and works on its own in any viewer.
// Source: https://github.com/Meltonian/meltonian-viewer (rpassist/rp_titler.lsl), LGPL 2.1
//
// Shows floating text above your head: status, RP name, title, up to 3 extra
// lines, mood and a "writing" indicator. Wear it on the Skull or Head.
//
// In any viewer:
//   * chat commands on channel 7, e.g.  /7 title Captain of the Sea Wolf   (/7 help)
//   * a menu:  /7 menu
//   * optional notecard "titles" with character presets (see the example notecard)
//   * /4 <text>  emote as your RP name      /3 <text>  scene narration, no name
//
// With Meltonian Viewer:
//   * the viewer keeps the titler in step with the character you pick in RP Assist
//     (name, title, lines, the "writing" indicator)
//   * /5 Name: <text> speaks as anyone, and "Send in world" posts are said under your
//     character's name. The viewer talks to the titler on a private channel derived
//     from your key; nothing else can drive it.
//   * older RP Assist relay HUDs still work as well.
//
// Everything is saved in the object, so it survives relogs and re-attaching.

integer gCmdChan = 7;            // can be changed with "channel = N" in the notecard
integer gPovChan = 4;            // /4 emote as your RP character   (/7 povchan N)
integer gSceneChan = 3;          // /3 scene narration with no name  (/7 scenechan N)
string  gNarrator = " ";         // name shown on /3 lines; a single space shows none
string  NOTECARD = "titles";

// ---- state (saved)
string  gName;
string  gTitle;
list    gLines;                  // up to 3
string  gMood;
string  gStatus = "IC";
vector  gColor = <1.0, 1.0, 1.0>;
float   gAlpha = 1.0;
integer gShow = TRUE;
integer gSync = TRUE;            // follow RP Assist's active character
integer gAutoAfk = TRUE;
integer gTypingOn = TRUE;        // show "writing" while you type or draft
integer gShowIC = FALSE;         // show [IC] as well as other statuses
string  gPreset;

// ---- runtime
integer gLPov;
integer gLScene;
integer gLLink;
string  gOutName;                // name for rp-link posts (RPAN), falls back to gName
integer gAway;
integer gTyping;
integer gDrafting;               // RP Assist says you're drafting a post
integer gLastHeard;              // last sync message from the relay HUD
integer gCmdListen;
integer gMenuChan;
integer gMenuListen;
integer gMenuExpire;
string  gAsk;                    // which field the text box is for
string  gMenu;                   // current menu page
key     gNoteQuery;
integer gNoteLine;
string  gNoteSection;
list    gPresetNames;
list    gNoteBuf;                // fields of the preset being read: name,title,lines,color

list COLOURS = [
    "White", <1.00, 1.00, 1.00>, "Gold",   <1.00, 0.84, 0.35>, "Red",    <1.00, 0.35, 0.35>,
    "Green", <0.45, 1.00, 0.45>, "Blue",   <0.50, 0.65, 1.00>, "Cyan",   <0.45, 1.00, 1.00>,
    "Purple",<0.78, 0.55, 1.00>, "Pink",   <1.00, 0.62, 0.85>, "Orange", <1.00, 0.62, 0.25>,
    "Silver",<0.80, 0.80, 0.86>, "Black",  <0.05, 0.05, 0.05>
];

integer titlerChannel() {
    return -1 - (integer)("0x" + llGetSubString((string)llGetOwner(), 0, 6));
}

// Positive channel for rp-link: avatars can only send long messages on positive channels.
// Must match link_channel() in rp_link.py.
integer linkChannel() {
    return 0x10000000 + (integer)("0x" + llGetSubString((string)llGetOwner(), 0, 5));
}

string trimStr(string s) { return llStringTrim(s, STRING_TRIM); }

// ------------------------------------------------------------------ save/load

save() {
    llLinksetDataWrite("state", llDumpList2String([
        llEscapeURL(gName), llEscapeURL(gTitle), llEscapeURL(llDumpList2String(gLines, "\n")),
        llEscapeURL(gMood), llEscapeURL(gStatus), (string)gColor, (string)gAlpha,
        gShow, gSync, gAutoAfk, gTypingOn, gShowIC, llEscapeURL(gPreset),
        gPovChan, gSceneChan, llEscapeURL(gNarrator)], "|"));
}

load() {
    string raw = llLinksetDataRead("state");
    if (raw == "") return;
    list f = llParseStringKeepNulls(raw, ["|"], []);
    if (llGetListLength(f) < 13) return;
    gName   = llUnescapeURL(llList2String(f, 0));
    gTitle  = llUnescapeURL(llList2String(f, 1));
    gLines  = splitLines(llUnescapeURL(llList2String(f, 2)));
    gMood   = llUnescapeURL(llList2String(f, 3));
    gStatus = llUnescapeURL(llList2String(f, 4));
    gColor  = (vector)llList2String(f, 5);
    gAlpha  = (float)llList2String(f, 6);
    gShow   = (integer)llList2String(f, 7);
    gSync   = (integer)llList2String(f, 8);
    gAutoAfk  = (integer)llList2String(f, 9);
    gTypingOn = (integer)llList2String(f, 10);
    gShowIC   = (integer)llList2String(f, 11);
    gPreset   = llUnescapeURL(llList2String(f, 12));
    if (llGetListLength(f) >= 16) {             // saved by a version with the chatter
        gPovChan   = (integer)llList2String(f, 13);
        gSceneChan = (integer)llList2String(f, 14);
        gNarrator  = llUnescapeURL(llList2String(f, 15));
    }
    if (gNarrator == "") gNarrator = " ";
    if (gStatus == "") gStatus = "IC";
}

list splitLines(string s) {
    list raw = llParseString2List(s, ["\n"], []);
    list out;
    integer i;
    for (i = 0; i < llGetListLength(raw) && llGetListLength(out) < 3; ++i) {
        string ln = trimStr(llList2String(raw, i));
        if (ln != "") out += [ln];
    }
    return out;
}

// ------------------------------------------------------------------ display

render() {
    if (!gShow) {
        llSetText("", ZERO_VECTOR, 0.0);
        return;
    }
    string st = gStatus;
    if (gAutoAfk && gAway) st = "AFK";
    list out;
    if (st != "IC" || gShowIC) out += ["[" + st + "]"];
    if (gName != "")  out += [gName];
    if (gTitle != "") out += [gTitle];
    out += gLines;
    if (gMood != "")  out += ["Mood: " + gMood];
    if (gTypingOn && (gTyping || gDrafting) && st != "AFK") out += ["~ writing ~"];

    vector c = gColor;
    float a = gAlpha;
    if (st == "OOC") c = <0.72, 0.72, 0.72>;
    if (st == "AFK") { c = <0.55, 0.55, 0.55>; a = gAlpha * 0.75; }
    // hover text is capped at 254 bytes by Second Life; it truncates the rest
    llSetText(llDumpList2String(out, "\n"), c, a);
}

changed_state() { save(); render(); }

// ------------------------------------------------------------------ setters

integer setColour(string v) {
    v = trimStr(v);
    integer i;
    for (i = 0; i < llGetListLength(COLOURS); i += 2) {
        if (llToLower(llList2String(COLOURS, i)) == llToLower(v)) {
            gColor = llList2Vector(COLOURS, i + 1);
            return TRUE;
        }
    }
    list n = llParseString2List(v, [" ", ",", "<", ">"], []);
    if (llGetListLength(n) == 3) {
        vector c = <(float)llList2String(n, 0), (float)llList2String(n, 1), (float)llList2String(n, 2)>;
        if (c.x > 1.0 || c.y > 1.0 || c.z > 1.0) c = c / 255.0;
        gColor = c;
        return TRUE;
    }
    return FALSE;
}

setStatus(string v) {
    v = trimStr(v);
    string u = llToUpper(v);
    if (u == "IC" || u == "OOC" || u == "AFK" || u == "BUSY") v = u;
    if (u == "BUSY") v = "Busy";
    if (v == "") v = "IC";
    gStatus = v;
}

setLine(integer idx, string v) {
    // idx 0..2; empty value removes the line
    v = trimStr(v);
    while (llGetListLength(gLines) < idx) gLines += [""];
    if (llGetListLength(gLines) == idx) gLines += [v];
    else gLines = llListReplaceList(gLines, [v], idx, idx);
    gLines = splitLines(llDumpList2String(gLines, "\n"));
}

integer applyPreset(string name) {
    string raw = llLinksetDataRead("p:" + llToLower(name));
    if (raw == "") return FALSE;
    list f = llParseStringKeepNulls(raw, ["|"], []);
    gName  = llUnescapeURL(llList2String(f, 0));
    gTitle = llUnescapeURL(llList2String(f, 1));
    gLines = splitLines(llUnescapeURL(llList2String(f, 2)));
    string col = llList2String(f, 3);
    if (col != "") gColor = (vector)col;
    gPreset = llUnescapeURL(llList2String(f, 4));
    gSync = FALSE;                      // a chosen preset stays until you switch back
    return TRUE;
}

// ------------------------------------------------------------------ notecard

readNotecard() {
    // clear old presets
    integer i;
    for (i = 0; i < llGetListLength(gPresetNames); ++i)
        llLinksetDataDelete("p:" + llToLower(llList2String(gPresetNames, i)));
    gPresetNames = [];
    gNoteSection = "";
    gNoteBuf = [];
    if (llGetInventoryType(NOTECARD) != INVENTORY_NOTECARD) return;
    gNoteLine = 0;
    gNoteQuery = llGetNotecardLine(NOTECARD, gNoteLine);
}

storeSection() {
    if (gNoteSection == "") return;
    list b = gNoteBuf + ["", "", "", ""];
    llLinksetDataWrite("p:" + llToLower(gNoteSection), llDumpList2String([
        llEscapeURL(llList2String(b, 0)), llEscapeURL(llList2String(b, 1)),
        llEscapeURL(llList2String(b, 2)), llList2String(b, 3), llEscapeURL(gNoteSection)], "|"));
    if (llListFindList(gPresetNames, [gNoteSection]) == -1) gPresetNames += [gNoteSection];
}

noteLine(string data) {
    string t = trimStr(data);
    if (t == "" || llGetSubString(t, 0, 0) == "#") return;
    if (llGetSubString(t, 0, 0) == "[" && llGetSubString(t, -1, -1) == "]") {
        storeSection();
        gNoteSection = trimStr(llGetSubString(t, 1, -2));
        gNoteBuf = [gNoteSection, "", "", ""];      // name defaults to the section name
        return;
    }
    integer eq = llSubStringIndex(t, "=");
    if (eq < 1) return;
    string k = llToLower(trimStr(llGetSubString(t, 0, eq - 1)));
    string v = trimStr(llGetSubString(t, eq + 1, -1));
    if (gNoteSection == "") {
        if (k == "channel" && (integer)v > 0) gCmdChan = (integer)v;
        return;
    }
    if (k == "name")  gNoteBuf = llListReplaceList(gNoteBuf, [v], 0, 0);
    else if (k == "title") gNoteBuf = llListReplaceList(gNoteBuf, [v], 1, 1);
    else if (k == "line") {
        string cur = llList2String(gNoteBuf, 2);
        if (cur != "") cur += "\n";
        gNoteBuf = llListReplaceList(gNoteBuf, [cur + v], 2, 2);
    }
    else if (k == "color" || k == "colour") {
        vector keep = gColor;
        if (setColour(v)) gNoteBuf = llListReplaceList(gNoteBuf, [(string)gColor], 3, 3);
        gColor = keep;
    }
}

// ------------------------------------------------------------------ menus

openMenu(string page) {
    key o = llGetOwner();
    if (!gMenuListen) {
        gMenuChan = -100000 - (integer)llFrand(1000000000.0);
        gMenuListen = llListen(gMenuChan, "", o, "");
    }
    gMenuExpire = llGetUnixTime() + 120;
    gMenu = page;
    string head = "RP Titler\n" + gName;
    if (gTitle != "") head += "\n" + gTitle;
    head += "\nStatus: " + gStatus;
    if (gSync) head += "   (following RP Assist)";
    else if (gPreset != "") head += "   (preset: " + gPreset + ")";

    if (page == "main") {
        string sh = "Hide";
        if (!gShow) sh = "Show";
        llDialog(o, head, ["Status", "Mood", "Preset", "Edit", "Colour", "Height", sh, "Options", "Close"], gMenuChan);
    } else if (page == "status") {
        llDialog(o, head + "\n\nSet status:", ["IC", "OOC", "AFK", "Busy", "Custom...", "Back"], gMenuChan);
    } else if (page == "edit") {
        llDialog(o, head + "\n\nEdit which line? (leave the box empty to remove a line)",
            ["Name", "Title", "Line 1", "Line 2", "Line 3", "Clear all", "Back"], gMenuChan);
    } else if (page == "colour") {
        list b = llList2ListStrided(COLOURS, 0, -1, 2);
        llDialog(o, head + "\n\nText colour (OOC and AFK are always grey):",
            ["Opacity", "Custom...", "Back"] + llList2List(b, 0, 8), gMenuChan);
    } else if (page == "opacity") {
        llDialog(o, head + "\n\nOpacity:", ["100%", "75%", "50%", "25%", "Back"], gMenuChan);
    } else if (page == "height") {
        llDialog(o, head + "\n\nMove the text:", ["Up", "Down", "Back", "Up a lot", "Down a lot"], gMenuChan);
    } else if (page == "preset") {
        list b = ["RP Assist", "Back"] + llList2List(gPresetNames, 0, 9);
        string note = "\n\nRP Assist = follow the character you pick in RP Assist.";
        if (llGetListLength(gPresetNames) == 0) note += "\nAdd presets in a notecard named \"titles\".";
        llDialog(o, head + note, b, gMenuChan);
    } else if (page == "options") {
        llDialog(o, head + "\n\nToggle options:",
            ["Sync " + onoff(!gSync), "Auto AFK " + onoff(!gAutoAfk),
             "Writing " + onoff(!gTypingOn), "Show IC " + onoff(!gShowIC), "Back"], gMenuChan);
    }
}

string onoff(integer v) { if (v) return "on"; return "off"; }

ask(string field, string prompt) {
    gAsk = field;
    gMenuExpire = llGetUnixTime() + 120;
    llTextBox(llGetOwner(), prompt, gMenuChan);
}

menuChoice(string m) {
    if (gAsk != "") {               // text box answer
        string f = gAsk;
        gAsk = "";
        if (f == "name")  gName = trimStr(m);
        else if (f == "title") gTitle = trimStr(m);
        else if (f == "line1") setLine(0, m);
        else if (f == "line2") setLine(1, m);
        else if (f == "line3") setLine(2, m);
        else if (f == "mood")  gMood = trimStr(m);
        else if (f == "status") setStatus(m);
        else if (f == "colour") {
            if (!setColour(m)) llOwnerSay("Titler: colour not understood. Use a name or \"r g b\".");
        }
        if (f == "name" || f == "title" || llGetSubString(f, 0, 3) == "line") gSync = FALSE;
        changed_state();
        if (f == "mood" || f == "status") openMenu("main");
        else if (f == "colour") openMenu("colour");
        else openMenu("edit");
        return;
    }
    if (m == "Close") { closeMenu(); return; }
    if (m == "Back") { openMenu("main"); return; }

    if (gMenu == "main") {
        if (m == "Status") openMenu("status");
        else if (m == "Mood") ask("mood", "Mood (leave empty to remove):");
        else if (m == "Preset") openMenu("preset");
        else if (m == "Edit") openMenu("edit");
        else if (m == "Colour") openMenu("colour");
        else if (m == "Height") openMenu("height");
        else if (m == "Options") openMenu("options");
        else if (m == "Hide" || m == "Show") { gShow = (m == "Show"); changed_state(); openMenu("main"); }
    } else if (gMenu == "status") {
        if (m == "Custom...") ask("status", "Custom status, e.g. Sparring, Do not disturb:");
        else { setStatus(m); changed_state(); openMenu("main"); }
    } else if (gMenu == "edit") {
        if (m == "Name") ask("name", "RP name:");
        else if (m == "Title") ask("title", "Title (empty to remove):");
        else if (m == "Line 1") ask("line1", "Line 1 (empty to remove):");
        else if (m == "Line 2") ask("line2", "Line 2 (empty to remove):");
        else if (m == "Line 3") ask("line3", "Line 3 (empty to remove):");
        else if (m == "Clear all") {
            gName = ""; gTitle = ""; gLines = []; gMood = ""; gSync = FALSE;
            changed_state(); openMenu("edit");
        }
    } else if (gMenu == "colour") {
        if (m == "Opacity") openMenu("opacity");
        else if (m == "Custom...") ask("colour", "Colour as \"r g b\", 0-255 or 0-1, e.g. 255 200 120:");
        else { setColour(m); changed_state(); openMenu("colour"); }
    } else if (gMenu == "opacity") {
        gAlpha = (float)llGetSubString(m, 0, -2) / 100.0;
        changed_state(); openMenu("colour");
    } else if (gMenu == "height") {
        float d = 0.0;
        if (m == "Up") d = 0.05;
        else if (m == "Down") d = -0.05;
        else if (m == "Up a lot") d = 0.25;
        else if (m == "Down a lot") d = -0.25;
        moveText(d);
        openMenu("height");
    } else if (gMenu == "preset") {
        if (m == "RP Assist") {
            gSync = TRUE;
            gPreset = "";
            llOwnerSay("Titler: following RP Assist. It updates when RP Assist next sends your character.");
            changed_state();
        } else if (applyPreset(m)) changed_state();
        openMenu("main");
    } else if (gMenu == "options") {
        if (llSubStringIndex(m, "Sync") == 0) gSync = !gSync;
        else if (llSubStringIndex(m, "Auto AFK") == 0) gAutoAfk = !gAutoAfk;
        else if (llSubStringIndex(m, "Writing") == 0) gTypingOn = !gTypingOn;
        else if (llSubStringIndex(m, "Show IC") == 0) gShowIC = !gShowIC;
        changed_state(); openMenu("options");
    }
}

closeMenu() {
    if (gMenuListen) llListenRemove(gMenuListen);
    gMenuListen = 0;
    gAsk = "";
}

moveText(float d) {
    if (d == 0.0) return;
    if (llGetAttached()) llSetPos(llGetLocalPos() + <0.0, 0.0, d>);
    else llSetPos(llGetPos() + <0.0, 0.0, d>);
}

// ------------------------------------------------------------------ commands

// ------------------------------------------------------------------ chatter

// UTF-8 length in bytes (Second Life's chat limit is 1024 bytes, not characters)
integer utf8len(string s) {
    string b = llStringToBase64(s);
    integer n = (llStringLength(b) * 3) / 4;
    if (llGetSubString(b, -2, -1) == "==") n -= 2;
    else if (llGetSubString(b, -1, -1) == "=") n -= 1;
    return n;
}

// Say text under a temporary object name, splitting anything over the chat limit.
// Continuation pieces start with "/me ..." so they read as the same emote.
speakAs(string who, string text) {
    string saved = llGetObjectName();
    llSetObjectName(who);
    while (text != "") {
        string piece = text;
        text = "";
        if (utf8len(piece) > 1000) {
            integer cut = llStringLength(piece);
            if (cut > 900) cut = 900;
            while (cut > 100 && utf8len(llGetSubString(piece, 0, cut - 1)) > 990) cut -= 50;
            integer i = cut - 1;
            while (i > cut / 2 && llGetSubString(piece, i, i) != " ") --i;
            if (i > cut / 2) cut = i;
            text = "/me ..." + trimStr(llGetSubString(piece, cut, -1));
            piece = llGetSubString(piece, 0, cut - 1);
        }
        llSay(0, piece);
    }
    llSetObjectName(saved);
}

povEmote(string msg) {
    msg = trimStr(msg);
    if (msg == "") return;
    string who = gName;
    if (who == "") who = llGetDisplayName(llGetOwner());
    // "/4 Ulisso Bayne smiles" works as well as "/4 smiles"
    if (llSubStringIndex(msg, who + " ") == 0 || llSubStringIndex(msg, who + "'") == 0)
        msg = trimStr(llDeleteSubString(msg, 0, llStringLength(who) - 1));
    if (llGetSubString(msg, 0, 2) == "/me") msg = trimStr(llDeleteSubString(msg, 0, 2));
    string glue = " ";
    if (llGetSubString(msg, 0, 0) == "'" || llGetSubString(msg, 0, 0) == ",") glue = "";
    speakAs(who, "/me" + glue + msg);
}

sceneLine(string msg) {
    msg = trimStr(msg);
    if (msg == "") return;
    speakAs(gNarrator, "/me " + msg);      // /me under a blank name shows the text on its own
}

integer setChannel(string which, string arg) {
    integer c = (integer)arg;
    if (c <= 0) { llOwnerSay("Titler: use a positive channel number."); return FALSE; }
    if ((which == "pov" && (c == gCmdChan || c == gSceneChan))
        || (which == "scene" && (c == gCmdChan || c == gPovChan))) {
        llOwnerSay("Titler: that channel is already in use.");
        return FALSE;
    }
    if (which == "pov") gPovChan = c;
    else gSceneChan = c;
    startListening();
    llOwnerSay("Titler: /" + (string)gPovChan + " emotes, /" + (string)gSceneChan + " narrates the scene.");
    return TRUE;
}

help() {
    string c = "/" + (string)gCmdChan + " ";
    llOwnerSay("RP Titler commands:\n"
        + c + "menu\n"
        + c + "name Ulisso Bayne     " + c + "title Captain of the Sea Wolf\n"
        + c + "line1 / line2 / line3 <text>   (no text removes the line)\n"
        + c + "mood wary     " + c + "status OOC   (or " + c + "ic, " + c + "ooc, " + c + "afk, " + c + "busy)\n"
        + c + "color gold   (or r g b)     " + c + "alpha 75\n"
        + c + "up / down     " + c + "show / hide     " + c + "preset <name>\n"
        + c + "sync on|off   (follow RP Assist's active character)\n"
        + c + "clear   (remove name, title, lines and mood)\n"
        + "/" + (string)gPovChan + " <text>  emote as your RP name     "
        + "/" + (string)gSceneChan + " <text>  scene narration, no name\n"
        + c + "narrator <name>   name on scene lines (none = no name)\n"
        + c + "povchan 4   " + c + "scenechan 3   change the chatter channels");
}

command(string msg) {
    msg = trimStr(msg);
    integer sp = llSubStringIndex(msg, " ");
    string cmd = llToLower(msg);
    string arg = "";
    if (sp != -1) {
        cmd = llToLower(llGetSubString(msg, 0, sp - 1));
        arg = trimStr(llGetSubString(msg, sp + 1, -1));
    }
    if (cmd == "menu") { openMenu("main"); return; }
    if (cmd == "help") { help(); return; }
    if (cmd == "name") { gName = arg; gSync = FALSE; }
    else if (cmd == "title") { gTitle = arg; gSync = FALSE; }
    else if (cmd == "line1" || cmd == "line") { setLine(0, arg); gSync = FALSE; }
    else if (cmd == "line2") { setLine(1, arg); gSync = FALSE; }
    else if (cmd == "line3") { setLine(2, arg); gSync = FALSE; }
    else if (cmd == "mood") gMood = arg;
    else if (cmd == "status") setStatus(arg);
    else if (cmd == "ic" || cmd == "ooc" || cmd == "afk" || cmd == "busy") setStatus(cmd);
    else if (cmd == "color" || cmd == "colour") {
        if (!setColour(arg)) { llOwnerSay("Titler: colour not understood."); return; }
    }
    else if (cmd == "alpha" || cmd == "opacity") {
        float a = (float)arg;
        if (a > 1.0) a = a / 100.0;
        if (a < 0.1) a = 0.1;
        if (a > 1.0) a = 1.0;
        gAlpha = a;
    }
    else if (cmd == "up") { moveText(0.05); return; }
    else if (cmd == "down") { moveText(-0.05); return; }
    else if (cmd == "show") gShow = TRUE;
    else if (cmd == "hide") gShow = FALSE;
    else if (cmd == "preset") {
        if (!applyPreset(arg)) { llOwnerSay("Titler: no preset called \"" + arg + "\". Presets: "
            + llDumpList2String(gPresetNames, ", ")); return; }
    }
    else if (cmd == "sync") gSync = (llToLower(arg) != "off");
    else if (cmd == "clear") { gName = ""; gTitle = ""; gLines = []; gMood = ""; gSync = FALSE; }
    else if (cmd == "narrator") { gNarrator = arg; if (gNarrator == "") gNarrator = " "; }
    else if (cmd == "povchan")   { if (!setChannel("pov", arg)) return; }
    else if (cmd == "scenechan") { if (!setChannel("scene", arg)) return; }
    else return;
    changed_state();
}

// sync from the RP Assist relay HUD: "RPA1|name|title|lines|writing" (fields URL-escaped)
syncFrom(string msg) {
    if (msg == "RPA0") {
        gDrafting = FALSE;
        render();
        return;
    }
    list f = llParseStringKeepNulls(msg, ["|"], []);
    if (llList2String(f, 0) != "RPA1" || llGetListLength(f) < 5) return;
    gLastHeard = llGetUnixTime();
    integer drafting = (integer)llList2String(f, 4);
    integer dirty = (drafting != gDrafting);
    gDrafting = drafting;
    string n = llUnescapeURL(llList2String(f, 1));
    if (gSync && n != "") {
        string t = llUnescapeURL(llList2String(f, 2));
        list ls = splitLines(llUnescapeURL(llList2String(f, 3)));
        if (n != gName || t != gTitle
            || llDumpList2String(ls, "\n") != llDumpList2String(gLines, "\n")) {
            gName = n;
            gTitle = t;
            gLines = ls;
            save();
            dirty = TRUE;
        }
    }
    if (dirty) render();
}

// messages from rp-link (sent as your own chat on the link channel):
//   RPAN|<escaped name>   name for the posts that follow
//   RPAS|<text>           say text under that name (text is not escaped)
//   RPA1|... / RPA0       titler sync, same as from the relay HUD
linkMessage(string msg) {
    string head = llGetSubString(msg, 0, 4);
    if (head == "RPAN|") { gOutName = llUnescapeURL(llGetSubString(msg, 5, -1)); return; }
    if (head == "RPAS|") {
        string who = gOutName;
        if (who == "") who = gName;
        if (who == "") who = llGetDisplayName(llGetOwner());
        speakAs(who, llGetSubString(msg, 5, -1));
        return;
    }
    if (msg == "MENU") { openMenu("main"); return; }
    syncFrom(msg);
}

// ------------------------------------------------------------------ events

startListening() {
    if (gCmdListen) llListenRemove(gCmdListen);
    if (gLPov) llListenRemove(gLPov);
    if (gLScene) llListenRemove(gLScene);
    if (gLLink) llListenRemove(gLLink);
    key o = llGetOwner();
    gCmdListen = llListen(gCmdChan, "", o, "");
    gLPov = llListen(gPovChan, "", o, "");
    gLScene = llListen(gSceneChan, "", o, "");
    gLLink = llListen(linkChannel(), "", o, "");
}

default {
    state_entry() {
        load();
        readNotecard();
        startListening();
        llListen(titlerChannel(), "", NULL_KEY, "");
        llSetTimerEvent(1.0);
        render();
        if (gName == "") llOwnerSay("RP Titler ready. Type /" + (string)gCmdChan
            + " help, or /" + (string)gCmdChan + " name Your RP Name");
    }

    on_rez(integer p) { llResetScript(); }

    changed(integer c) {
        if (c & CHANGED_OWNER) { llLinksetDataReset(); llResetScript(); }
        if (c & CHANGED_INVENTORY) readNotecard();
    }

    dataserver(key q, string data) {
        if (q != gNoteQuery) return;
        if (data == EOF) {
            storeSection();
            if (llGetListLength(gPresetNames))
                llOwnerSay("Titler: loaded presets: " + llDumpList2String(gPresetNames, ", "));
            // the notecard may have changed the command channel
            startListening();
            return;
        }
        noteLine(data);
        gNoteQuery = llGetNotecardLine(NOTECARD, ++gNoteLine);
    }

    listen(integer chan, string name, key id, string msg) {
        if (chan == gMenuChan) { menuChoice(msg); return; }
        if (chan == gPovChan && id == llGetOwner()) { povEmote(msg); return; }
        if (chan == gSceneChan && id == llGetOwner()) { sceneLine(msg); return; }
        if (chan == linkChannel() && id == llGetOwner()) { linkMessage(msg); return; }
        if (chan == gCmdChan) { command(msg); return; }
        if (chan == titlerChannel()) {
            if (llGetOwnerKey(id) != llGetOwner()) return;
            if (msg == "MENU") { openMenu("main"); return; }
            syncFrom(msg);
        }
    }

    timer() {
        integer info = llGetAgentInfo(llGetOwner());
        integer away = ((info & AGENT_AWAY) != 0);
        integer typing = ((info & AGENT_TYPING) != 0);
        // drafting flag lapses if the relay HUD goes quiet (detached, logged off)
        if (gDrafting && llGetUnixTime() - gLastHeard > 90) { gDrafting = FALSE; render(); }
        if (away != gAway || typing != gTyping) {
            gAway = away;
            gTyping = typing;
            render();
        }
        if (gMenuListen && llGetUnixTime() > gMenuExpire) closeMenu();
    }
}
