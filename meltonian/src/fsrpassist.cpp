/**
 * @file fsrpassist.cpp
 * @brief RP Assist inside the viewer (see fsrpassist.h).
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fsrpassist.h"

#include "fscommon.h"
#include "fsrplooks.h"
#include "fsnearbychathub.h"
#include "llagent.h"
#include "llchatentry.h"
#include "lllineeditor.h"
#include "lltextbox.h"
#include "lluictrlfactory.h"
#include "llvoavatar.h"
#include "llapp.h"
#include "llavatarname.h"
#include "llavatarnamecache.h"
#include "llchat.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "lldate.h"
#include "lldir.h"
#include "lleventtimer.h"
#include "llfile.h"
#include "llfloaterimnearbychathandler.h"
#include "llfloaterreg.h"
#include "llfocusmgr.h"
#include "llnotificationmanager.h"
#include "llnotificationsutil.h"
#include "llsdjson.h"
#include "llsecapi.h"
#include "llui.h"
#include "lluicolor.h"
#include "lluri.h"
#include "llviewercontrol.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "llworld.h"

#include <boost/json.hpp>
#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <set>

// ============================================================================ constants

namespace
{
    constexpr F64    SCENE_WINDOW_SECS   = 120 * 60;   // transcript window
    constexpr F64    ACTIVE_SECS         = 20 * 60;    // who counts as "in the scene"
    constexpr size_t MAX_ENTRIES         = 3000;
    constexpr size_t MAX_HIGHLIGHTS      = 40;
    constexpr size_t MAX_SOURCE_CHARS    = 300000;
    constexpr size_t MAX_NPC_SOURCE_CHARS = 120000;
    constexpr size_t SAY_LIMIT           = 1000;       // bytes per chat line (SL limit is 1024)
    constexpr size_t MAX_FETCH_BYTES     = 5 * 1024 * 1024;
    const char*      ANTHROPIC_URL       = "https://api.anthropic.com/v1/messages";
    const char*      KEY_STORE_TYPE      = "rpassist";
    const char*      KEY_STORE_ID        = "anthropic_api_key";   // Anthropic; other services: "<id>_api_key"
    const char*      OPENAI_URL          = "https://api.openai.com/v1/responses";
    const char*      GEMINI_URL          = "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions";
    const char*      OPENROUTER_URL      = "https://openrouter.ai/api/v1/chat/completions";

    std::string keyStoreId(const std::string& provider)
    {
        return provider == "anthropic" ? std::string(KEY_STORE_ID) : provider + "_api_key";
    }

    // text of a string, or of a list of content blocks ({"type":"text","text":...})
    std::string flattenText(const LLSD& v)
    {
        if (v.isString()) return v.asString();
        std::string out;
        if (v.isArray())
        {
            for (const auto& b : llsd::inArray(v))
            {
                const std::string t = b.isMap() ? b["text"].asString() : b.asString();
                if (t.empty()) continue;
                if (!out.empty()) out += "\n\n";
                out += t;
            }
        }
        return out;
    }

    LLSD parseJson(const std::string& text);   // defined below

    // The HTTP status of a coroutine reply (200, 401...), or 0 when no answer came back.
    // (LLCore keeps the HTTP code in "type"; "status" is its own error number.)
    S32 httpCode(const LLSD& result)
    {
        const LLSD& http = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
        const S32 type = http[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_TYPE].asInteger();
        return (type >= 100 && type <= 999) ? type : 0;
    }

    // The reply's body: the raw reply on success, the error body otherwise.
    std::string httpBody(const LLSD& result)
    {
        const LLSD::Binary raw = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
        if (!raw.empty()) return std::string(raw.begin(), raw.end());
        return result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]["error_body"].asString();
    }

    // POST JSON from a coroutine; done(code, parsed body, status text)
    void postJson(const std::string& name, const std::string& url, const std::vector<std::pair<std::string, std::string>>& extra_headers,
                  const std::string& json, std::function<void(S32, const LLSD&, const std::string&)> done)
    {
        LLCoros::instance().launch(name, [name, url, extra_headers, json, done]()
        {
            auto adapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>(name, LLCore::HttpRequest::DEFAULT_POLICY_ID);
            LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
            LLCore::HttpOptions::ptr_t options = std::make_shared<LLCore::HttpOptions>();
            options->setTimeout(300);
            options->setTransferTimeout(300);
            options->setRetries(0);
            LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
            for (const auto& h : extra_headers) headers->append(h.first, h.second);
            headers->append("Content-Type", "application/json");
            headers->append("Accept", "application/json");
            LLCore::BufferArray::ptr_t rawbody(new LLCore::BufferArray);
            rawbody->append(json.data(), json.size());

            LLSD result = adapter->postRawAndSuspend(request, url, rawbody, options, headers);
            if (LLApp::isExiting() || !FSRPAssist::instanceExists()) return;

            LLSD http = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
            const S32 code = httpCode(result);
            const std::string resp = httpBody(result);
            LLSD parsed;
            try
            {
                if (!resp.empty()) parsed = parseJson(resp);
            }
            catch (const std::exception&) {}
            done(code, parsed, LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(http).toString());
        });
    }

    std::string errorMessage(const LLSD& parsed)
    {
        // {"error":{"message":...}}, [{"error":{...}}] (Gemini) or {"error":"..."}
        const LLSD& e = parsed.isArray() && parsed.size() ? parsed[0]["error"] : parsed["error"];
        if (e.isString()) return e.asString();
        return e["message"].asString();
    }

    const char* INSTRUCTIONS =
        "You are a writing partner for a Second Life roleplayer. You draft posts for their character; the player reviews, edits and posts everything themselves.\n"
        "\n"
        "RULES\n"
        "- Write only this character's actions, speech and thoughts. Never write actions, dialogue, reactions, feelings or outcomes for anyone else's character, and never decide whether another character's action succeeds.\n"
        "- Respond to what actually happened in the scene, and leave openings other players can respond to.\n"
        "- Keep the character consistent with the dossier: voice, history, relationships, and what they do and don't know. Use setting lore from the sources, and don't contradict it.\n"
        "- If the dossier says nothing about something, keep it vague rather than inventing major facts.\n"
        "- No out-of-character commentary inside a post.\n"
        "\n"
        "OUTPUT FORMAT\n"
        "- When asked for options, give exactly the number requested, each starting with a line \"### Option k: <three-to-six-word label>\", followed only by the post text.\n"
        "- When revising, return the revised post(s) in the same format (\"### Option 1: ...\" for a single revision).\n"
        "- If the player asks a question instead of requesting a post, answer briefly in plain text with no headings.";

    const char* NPC_INSTRUCTIONS =
        "You are playing the OTHER characters in a solo Second Life roleplay test scene. The player is testing their writing tool and plays one character; you play everyone else.\n"
        "\n"
        "RULES\n"
        "- Never write actions, speech, thoughts or outcomes for the player's character. React to what they did and leave them something to respond to: a question, a challenge, an action, a choice.\n"
        "- Stay consistent with the setting lore and posting style given below. Write like a typical player in that sim would.\n"
        "- Use the scene-partner names you are given. If none are given, invent one or two fitting characters and keep using the same names for the rest of the scene.\n"
        "- Keep each post to the requested length.\n"
        "\n"
        "OUTPUT\n"
        "Return only JSON, no prose and no code fences:\n"
        "{\"posts\": [{\"speaker\": \"Name\", \"emote\": true, \"text\": \"...\"}]}\n"
        "- emote true: an action pose written in third person starting right after the name, e.g. \"draws his sword and steps forward.\" (or \"'s eyes narrow.\" for a possessive)\n"
        "- emote false: spoken chat, the words only.";

    const char* HL_INSTRUCTIONS =
        "You summarise posts from a Second Life roleplay scene for one player, so they can follow\n"
        "the scene at a glance without reading every paragraph.\n"
        "\n"
        "Return only JSON, no prose and no code fences:\n"
        "{\"bullets\": [\"...\", \"...\"], \"for_you\": true}\n"
        "- 2 to 4 bullets, each under 20 words: what the character did, the key thing they said (a short quote\n"
        "  if it matters), and any hook, question, threat or opening someone could respond to.\n"
        "- for_you: true if the post addresses, mentions, touches or affects the player's character.\n"
        "- Plain and factual. Don't invent anything that isn't in the post.";

    const char* BUILDER_INSTRUCTIONS =
        "You help a Second Life roleplayer create an original character for group roleplay. You get the character sheet "
        "so far as JSON, optional setting lore, and the player's request.\n"
        "\n"
        "Return the complete updated sheet as JSON with exactly the same keys, every value a string, plus a key "
        "\"comment\": one or two sentences telling the player what you changed or suggest next.\n"
        "\n"
        "RULES\n"
        "- Keep everything the player wrote unless the request asks to change it. Fill empty fields so they fit what is there and the setting.\n"
        "- Make the character playable in a group scene: wants, tensions, secrets or hooks that give other players reasons to interact.\n"
        "- Stay consistent with the setting lore. Real places, factions and houses from the lore are fine to use where the setting allows.\n"
        "- The character must be original: never copy or imitate a character from a book, film, game or show, and don't reuse canon characters' names.\n"
        "- Concrete and specific beats generic. Background: two to four paragraphs. titler_title: a short in-world title, under 40 characters.\n"
        "- regions: comma-separated Second Life region names; only change them if asked.\n"
        "- Return only JSON, no prose and no code fences.";

    const char* CONTINUITY_INSTRUCTIONS =
        "You check a Second Life roleplay post for continuity before the player sends it. You get the character's dossier "
        "(sheet, notes, posting style, setting sources), the recent scene, and the post.\n"
        "\n"
        "Look only for real problems:\n"
        "- contradictions with the character's established facts (name, age, history, relationships, abilities, what they know)\n"
        "- contradictions with the setting lore in the sources (places, factions, titles, technology, magic)\n"
        "- contradictions with what has already happened in the scene (positions, injuries, objects, who said what)\n"
        "- actions, speech or outcomes written for another player's character (godmoding)\n"
        "\n"
        "Don't comment on style, length or word choice, and don't rewrite the post.\n"
        "\n"
        "OUTPUT\n"
        "If there are no problems, reply with exactly: No continuity problems found.\n"
        "Otherwise list each problem as a line starting with \"- \": quote the words briefly, say what they contradict, "
        "and suggest a fix in a few words. At most 6 lines, most serious first. Plain text, no headings.";

    // Number the parts of a post split over several chat lines ("(1/3)"), when the setting asks for it.
    void numberParts(std::vector<std::string>& lines)
    {
        if (lines.size() < 2 || !gSavedSettings.getBOOL("RPAssistNumberParts")) return;
        for (size_t i = 0; i < lines.size(); ++i)
        {
            lines[i] += llformat(" (%d/%d)", (S32)i + 1, (S32)lines.size());
        }
    }

    const std::vector<std::pair<std::string, std::string>>& lengths()
    {
        static const std::vector<std::pair<std::string, std::string>> sLengths = {
            { "short",  "one to three sentences" },
            { "medium", "one paragraph, roughly 60-120 words" },
            { "long",   "two or three paragraphs, roughly 150-300 words" },
        };
        return sLengths;
    }

    std::string lengthText(const std::string& name)
    {
        for (const auto& l : lengths())
        {
            if (l.first == name) return l.second;
        }
        return "";
    }

    // ======================================================================== helpers

    F64 nowSecs() { return LLDate::now().secondsSinceEpoch(); }

    std::string formatLocal(F64 ts, const char* fmt)
    {
        time_t t = (time_t)ts;
        tm local{};
#if LL_WINDOWS
        localtime_s(&local, &t);
#else
        localtime_r(&t, &local);
#endif
        char buf[64];
        strftime(buf, sizeof(buf), fmt, &local);
        return buf;
    }

    std::string hhmm(F64 ts) { return formatLocal(ts, "%H:%M"); }

    std::string trimmed(std::string s)
    {
        LLStringUtil::trim(s);
        return s;
    }

    std::string lower(std::string s)
    {
        LLStringUtil::toLower(s);
        return s;
    }

    bool startsWith(const std::string& s, const std::string& prefix)
    {
        return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
    }

    std::vector<std::string> splitList(const std::string& s, size_t max_items = 64)
    {
        std::vector<std::string> out;
        std::string cur;
        auto flush = [&]()
        {
            std::string t = trimmed(cur);
            if (!t.empty() && out.size() < max_items) out.push_back(t);
            cur.clear();
        };
        for (char c : s)
        {
            if (c == ',' || c == '\n' || c == '\r') flush();
            else cur += c;
        }
        flush();
        return out;
    }

    LLSD toArray(const std::vector<std::string>& v)
    {
        LLSD a = LLSD::emptyArray();
        for (const auto& s : v) a.append(s);
        return a;
    }

    std::vector<std::string> fromArray(const LLSD& a)
    {
        std::vector<std::string> out;
        if (a.isArray())
        {
            for (const auto& v : llsd::inArray(a)) out.push_back(v.asString());
        }
        else if (a.isString())
        {
            out = splitList(a.asString());
        }
        return out;
    }

    std::string join(const std::vector<std::string>& v, const std::string& sep)
    {
        std::string out;
        for (size_t i = 0; i < v.size(); ++i)
        {
            if (i) out += sep;
            out += v[i];
        }
        return out;
    }

    std::string newId(size_t len)
    {
        std::string s = LLUUID::generateNewID().asString();
        s.erase(std::remove(s.begin(), s.end(), '-'), s.end());
        return s.substr(0, len);
    }

    bool isHexId(const std::string& s, size_t len)
    {
        if (s.size() != len) return false;
        return std::all_of(s.begin(), s.end(), [](char c) { return std::isxdigit((unsigned char)c) && !std::isupper((unsigned char)c); });
    }

    // Collapse runs of spaces/tabs, trim each line, at most one blank line in a row.
    std::string tidy(const std::string& in)
    {
        std::string text;
        text.reserve(in.size());
        for (size_t i = 0; i < in.size(); ++i)
        {
            char c = in[i];
            if (c == '\r')
            {
                if (i + 1 < in.size() && in[i + 1] == '\n') continue;
                c = '\n';
            }
            // non-breaking space (UTF-8 C2 A0) counts as a space
            if ((unsigned char)c == 0xC2 && i + 1 < in.size() && (unsigned char)in[i + 1] == 0xA0)
            {
                ++i;
                c = ' ';
            }
            text += (c == '\t') ? ' ' : c;
        }
        std::string out;
        out.reserve(text.size());
        std::string line;
        S32 blank_run = 0;
        auto emit = [&]()
        {
            // collapse spaces inside the line
            std::string collapsed;
            bool space = false;
            for (char ch : line)
            {
                if (ch == ' ')
                {
                    space = true;
                    continue;
                }
                if (space && !collapsed.empty()) collapsed += ' ';
                space = false;
                collapsed += ch;
            }
            if (collapsed.empty())
            {
                ++blank_run;
            }
            else
            {
                if (!out.empty()) out += (blank_run > 0) ? "\n\n" : "\n";
                out += collapsed;
                blank_run = 0;
            }
            line.clear();
        };
        for (char c : text)
        {
            if (c == '\n') emit();
            else line += c;
        }
        emit();
        return out;
    }

    bool validUtf8(const std::string& s)
    {
        size_t i = 0;
        while (i < s.size())
        {
            const unsigned char c = (unsigned char)s[i];
            size_t n = 0;
            if (c < 0x80) n = 0;
            else if ((c >> 5) == 0x6) n = 1;
            else if ((c >> 4) == 0xE) n = 2;
            else if ((c >> 3) == 0x1E) n = 3;
            else return false;
            if (i + n >= s.size() && n > 0) return false;
            for (size_t k = 1; k <= n; ++k)
            {
                if (((unsigned char)s[i + k] >> 6) != 0x2) return false;
            }
            i += n + 1;
        }
        return true;
    }

    // Bytes that aren't valid UTF-8 are treated as Latin-1 (close enough for cp1252 text files).
    std::string decodeBytes(const std::string& data)
    {
        if (validUtf8(data)) return data;
        std::string out;
        out.reserve(data.size() * 2);
        for (unsigned char c : data)
        {
            if (c < 0x80)
            {
                out += (char)c;
            }
            else
            {
                out += (char)(0xC0 | (c >> 6));
                out += (char)(0x80 | (c & 0x3F));
            }
        }
        return out;
    }

    void appendUtf8(std::string& out, U32 cp)
    {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
        else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    }

    std::string decodeEntities(const std::string& in)
    {
        static const std::map<std::string, std::string> named = {
            { "amp", "&" }, { "lt", "<" }, { "gt", ">" }, { "quot", "\"" }, { "apos", "'" }, { "nbsp", " " },
            { "mdash", "\xE2\x80\x94" }, { "ndash", "\xE2\x80\x93" }, { "hellip", "\xE2\x80\xA6" },
            { "rsquo", "\xE2\x80\x99" }, { "lsquo", "\xE2\x80\x98" }, { "rdquo", "\xE2\x80\x9D" }, { "ldquo", "\xE2\x80\x9C" },
        };
        std::string out;
        out.reserve(in.size());
        for (size_t i = 0; i < in.size(); ++i)
        {
            if (in[i] == '&')
            {
                size_t semi = in.find(';', i);
                if (semi != std::string::npos && semi - i <= 10)
                {
                    std::string ent = in.substr(i + 1, semi - i - 1);
                    if (!ent.empty() && ent[0] == '#')
                    {
                        U32 cp = 0;
                        try
                        {
                            cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                                ? (U32)std::stoul(ent.substr(2), nullptr, 16) : (U32)std::stoul(ent.substr(1));
                        }
                        catch (...) { cp = 0; }
                        if (cp > 0 && cp < 0x110000)
                        {
                            appendUtf8(out, cp);
                            i = semi;
                            continue;
                        }
                    }
                    auto it = named.find(lower(ent));
                    if (it != named.end())
                    {
                        out += it->second;
                        i = semi;
                        continue;
                    }
                }
            }
            out += in[i];
        }
        return out;
    }

    // Plain text from an HTML page: drops scripts/styles, keeps paragraph breaks and headings.
    std::string htmlToText(const std::string& html)
    {
        static const std::set<std::string> skip = { "script", "style", "noscript", "svg", "head", "template", "iframe" };
        static const std::set<std::string> block = { "p", "div", "br", "li", "tr", "h1", "h2", "h3", "h4", "h5", "h6",
                                                     "section", "article", "blockquote", "pre", "table", "ul", "ol", "dd", "dt" };
        std::string out;
        out.reserve(html.size() / 2);
        size_t i = 0;
        while (i < html.size())
        {
            if (html[i] != '<')
            {
                size_t next = html.find('<', i);
                if (next == std::string::npos) next = html.size();
                out.append(html, i, next - i);
                i = next;
                continue;
            }
            if (html.compare(i, 4, "<!--") == 0)
            {
                size_t end = html.find("-->", i + 4);
                i = (end == std::string::npos) ? html.size() : end + 3;
                continue;
            }
            size_t close = html.find('>', i);
            if (close == std::string::npos) break;
            std::string tag = html.substr(i + 1, close - i - 1);
            i = close + 1;
            bool closing = !tag.empty() && tag[0] == '/';
            size_t start = closing ? 1 : 0;
            size_t end = start;
            while (end < tag.size() && (std::isalnum((unsigned char)tag[end]))) ++end;
            std::string name = lower(tag.substr(start, end - start));
            if (!closing && skip.count(name))
            {
                // jump past the matching close tag
                std::string lower_rest_tag = "</" + name;
                size_t pos = i;
                while (true)
                {
                    size_t found = html.find("</", pos);
                    if (found == std::string::npos) { i = html.size(); break; }
                    if (lower(html.substr(found, lower_rest_tag.size())) == lower_rest_tag)
                    {
                        size_t gt = html.find('>', found);
                        i = (gt == std::string::npos) ? html.size() : gt + 1;
                        break;
                    }
                    pos = found + 2;
                }
                continue;
            }
            if (block.count(name))
            {
                out += '\n';
                if (!closing && (name == "h1" || name == "h2" || name == "h3" || name == "h4")) out += "## ";
            }
        }
        return tidy(decodeEntities(out));
    }

    std::string rewriteUrl(const std::string& url)
    {
        // Google Docs: fetch the plain-text export instead of the editor page
        const std::string prefix = "https://docs.google.com/document/d/";
        if (startsWith(url, prefix))
        {
            size_t end = url.find_first_of("/?#", prefix.size());
            std::string id = url.substr(prefix.size(), end == std::string::npos ? std::string::npos : end - prefix.size());
            if (!id.empty()) return prefix + id + "/export?format=txt";
        }
        return url;
    }

    // Split into pieces of at most `limit` UTF-8 bytes, preferring sentence ends, then spaces.
    std::vector<std::string> splitBytes(std::string text, size_t limit)
    {
        std::vector<std::string> out;
        while (text.size() > limit)
        {
            size_t cut = limit;
            while (cut > 0 && ((unsigned char)text[cut] >> 6) == 0x2) --cut;   // don't split a character
            std::string window = text.substr(0, cut);
            size_t idx = std::string::npos;
            for (const char* s : { ". ", "! ", "? ", ".\" ", "?\" ", "!\" " })
            {
                size_t f = window.rfind(s);
                if (f != std::string::npos && (idx == std::string::npos || f > idx)) idx = f;
            }
            if (idx != std::string::npos && idx > cut / 2)
            {
                size_t sp = window.find(' ', idx + 1);
                idx = (sp != std::string::npos) ? sp : idx + 1;
            }
            else
            {
                idx = window.rfind(' ');
            }
            if (idx == std::string::npos || idx == 0) idx = cut;
            std::string piece = text.substr(0, idx);
            LLStringUtil::trimTail(piece);
            out.push_back(piece);
            text = text.substr(idx);
            LLStringUtil::trimHead(text);
        }
        if (!text.empty()) out.push_back(text);
        return out;
    }

    std::string regexEscape(const std::string& s)
    {
        static const std::string special = R"(\^$.|?*+()[]{}-)";
        std::string out;
        for (char c : s)
        {
            if (special.find(c) != std::string::npos) out += '\\';
            out += c;
        }
        return out;
    }

    LLSD parseJson(const std::string& text)
    {
        return LlsdFromJson(boost::json::parse(text));
    }

    std::string toJson(const LLSD& sd)
    {
        return boost::json::serialize(LlsdToJson(sd));
    }

    // First {...} block in a model reply, parsed.
    LLSD jsonObjectIn(const std::string& text)
    {
        size_t a = text.find('{');
        size_t b = text.rfind('}');
        if (a == std::string::npos || b == std::string::npos || b < a)
        {
            throw std::runtime_error("reply wasn't in the expected format");
        }
        try
        {
            return parseJson(text.substr(a, b - a + 1));
        }
        catch (const std::exception&)
        {
            throw std::runtime_error("reply wasn't valid JSON");
        }
    }

    LLSD readJsonFile(const std::string& path)
    {
        llifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in.is_open()) return LLSD();
        std::stringstream ss;
        ss << in.rdbuf();
        try
        {
            return parseJson(ss.str());
        }
        catch (const std::exception& e)
        {
            LL_WARNS("RPAssist") << "Bad JSON in " << path << ": " << e.what() << LL_ENDL;
            return LLSD();
        }
    }

    void writeJsonFile(const std::string& path, const LLSD& sd)
    {
        const std::string tmp = path + ".tmp";
        {
            llofstream out(tmp.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
            if (!out.is_open())
            {
                LL_WARNS("RPAssist") << "Can't write " << tmp << LL_ENDL;
                return;
            }
            out << toJson(sd);
        }
        LLFile::remove(path, ENOENT);
        LLFile::rename(tmp, path);
    }

    std::string readFileBytes(const std::string& path, size_t max_bytes)
    {
        llifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in.is_open()) throw std::runtime_error("Can't open " + path);
        std::string data;
        data.resize(max_bytes + 1);
        in.read(&data[0], (std::streamsize)data.size());
        data.resize((size_t)in.gcount());
        if (data.size() > max_bytes) throw std::runtime_error("File is larger than 10 MB.");
        return data;
    }

    // "### Option 2: Quiet threat" headed sections; one "Reply" when there are none.
    std::vector<FSRPAssist::Option> parseOptions(const std::string& text)
    {
        std::vector<FSRPAssist::Option> out;
        std::istringstream in(text);
        std::string line;
        FSRPAssist::Option* cur = nullptr;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string t = trimmed(line);
            bool heading = false;
            std::string label;
            if (startsWith(t, "###"))
            {
                std::string rest = trimmed(t.substr(3));
                if (startsWith(lower(rest), "option"))
                {
                    rest = trimmed(rest.substr(6));
                    size_t d = 0;
                    while (d < rest.size() && std::isdigit((unsigned char)rest[d])) ++d;
                    if (d > 0)
                    {
                        std::string num = rest.substr(0, d);
                        rest = trimmed(rest.substr(d));
                        for (const char* sep : { ":", "-", "\xE2\x80\x94", "\xE2\x80\x93" })
                        {
                            if (startsWith(rest, sep))
                            {
                                rest = trimmed(rest.substr(strlen(sep)));
                                break;
                            }
                        }
                        heading = true;
                        label = rest.empty() ? "Option " + num : rest;
                    }
                }
            }
            if (heading)
            {
                out.push_back({ label, "" });
                cur = &out.back();
            }
            else if (cur)
            {
                cur->text += (cur->text.empty() ? "" : "\n") + line;
            }
        }
        for (auto& o : out) o.text = trimmed(o.text);
        if (out.empty()) out.push_back({ "Reply", trimmed(text) });
        return out;
    }

    std::string sayText(const std::string& speaker, const std::string& body, bool emote)
    {
        if (emote) return speaker + (startsWith(body, "'") ? "" : " ") + body;
        return speaker + ": " + body;
    }

    S32 linkChannel()
    {
        std::string id = gAgentID.asString();
        if (id.size() < 6) return 0;
        return 0x10000000 + (S32)std::stol(id.substr(0, 6), nullptr, 16);
    }

    F64 distanceTo(const LLUUID& id)
    {
        if (id.isNull()) return -1.0;
        LLVector3d pos;
        if (LLWorld::getInstance()->getAvatar(id, pos)) return dist_vec(pos, gAgent.getPositionGlobal());
        if (LLViewerObject* obj = gObjectList.findObject(id)) return dist_vec(obj->getPositionGlobal(), gAgent.getPositionGlobal());
        return -1.0;
    }
}

// ============================================================================ timer

class FSRPAssistTimer : public LLEventTimer
{
public:
    FSRPAssistTimer() : LLEventTimer(1.0f) {}
    bool tick() override
    {
        if (FSRPAssist::instanceExists())
        {
            FSRPAssist::instance().onTick();
        }
        return false;
    }
};

// ============================================================================ lifecycle

FSRPAssist::FSRPAssist()
{
    using namespace std::regex_constants;
    mOocRes.emplace_back("^\\s*\\(\\(");
    mOocRes.emplace_back("^\\s*\\[\\[");
    mOocRes.emplace_back("^\\s*ooc\\b", ECMAScript | icase);
    mOocRes.emplace_back("\\)\\)\\s*$");
    mSceneStart = nowSecs();
}

FSRPAssist::~FSRPAssist()
{
    mChatConnection.disconnect();
}

void FSRPAssist::init()
{
    if (mInitialized) return;
    mInitialized = true;

    LLFile::mkdir(dataDir());
    LLFile::mkdir(gDirUtilp->add(dataDir(), "profiles"));
    LLFile::mkdir(gDirUtilp->add(dataDir(), "chatlog"));

    loadState();
    chatlogPrune();
    refreshProfile();
    chatlogRestore();

    if (auto handler = LLNotificationsUI::LLNotificationManager::instance().getChatHandler())
    {
        mChatConnection = handler->addNewChatCallback([](const LLSD& chat)
        {
            if (FSRPAssist::instanceExists()) FSRPAssist::instance().onNearbyChat(chat);
        });
    }
    mTimer = std::make_unique<FSRPAssistTimer>();
    LL_INFOS("RPAssist") << "RP Assist ready; data in " << dataDir() << LL_ENDL;
}

std::string FSRPAssist::dataDir() const
{
    return gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "rpassist");
}

std::vector<std::string> FSRPAssist::lengthNames()
{
    std::vector<std::string> out;
    for (const auto& l : lengths()) out.push_back(l.first);
    return out;
}

// ============================================================================ persistence

void FSRPAssist::loadState()
{
    LLSD st = readJsonFile(gDirUtilp->add(dataDir(), "state.json"));
    mManualPid = st["manual_pid"].asString();
    mRegion = st["region"].asString();
    mWatch = fromArray(st["watch"]);
    if (mWatch.size() > 12) mWatch.resize(12);
    for (const std::string& r : fromArray(st["rp_on"])) mRpOn.insert(lower(r));
    for (const std::string& r : fromArray(st["rp_off"])) mRpOff.insert(lower(r));
}

void FSRPAssist::saveState() const
{
    LLSD st;
    st["manual_pid"] = mManualPid;
    st["region"] = mRegion;
    st["watch"] = toArray(mWatch);
    st["rp_on"] = toArray(std::vector<std::string>(mRpOn.begin(), mRpOn.end()));
    st["rp_off"] = toArray(std::vector<std::string>(mRpOff.begin(), mRpOff.end()));
    writeJsonFile(gDirUtilp->add(dataDir(), "state.json"), st);
}

void FSRPAssist::chatlogAppend(const Entry& e) const
{
    LLSD ln;
    ln["t"] = e.ts;
    ln["n"] = e.speaker;
    ln["m"] = e.emote ? "/me" + std::string(startsWith(e.text, "'") ? "" : " ") + e.text : e.text;
    ln["me"] = e.me;
    ln["obj"] = e.obj;
    ln["region"] = mRegion;
    const std::string path = gDirUtilp->add(gDirUtilp->add(dataDir(), "chatlog"), formatLocal(e.ts, "%Y-%m-%d") + ".jsonl");
    llofstream out(path.c_str(), std::ios::out | std::ios::binary | std::ios::app);
    if (out.is_open()) out << toJson(ln) << "\n";
}

void FSRPAssist::chatlogPrune() const
{
    S32 days = llmax(1, gSavedSettings.getS32("RPAssistRetentionDays"));
    const std::string cutoff = formatLocal(nowSecs() - days * 86400.0, "%Y-%m-%d");
    const std::string dir = gDirUtilp->add(dataDir(), "chatlog");
    for (const std::string& f : gDirUtilp->getFilesInDir(dir))
    {
        if (f.size() == 16 && f.substr(10) == ".jsonl" && f.substr(0, 10) < cutoff)
        {
            LLFile::remove(gDirUtilp->add(dir, f));
            LL_INFOS("RPAssist") << "Deleted chat log " << f << " (older than " << days << " days)" << LL_ENDL;
        }
    }
}

void FSRPAssist::chatlogRestore()
{
    const F64 now = nowSecs();
    const F64 cutoff = now - SCENE_WINDOW_SECS;
    const std::string dir = gDirUtilp->add(dataDir(), "chatlog");
    mSuppress = true;
    mSceneStart = cutoff;
    for (F64 day : { now - 86400.0, now })
    {
        llifstream in(gDirUtilp->add(dir, formatLocal(day, "%Y-%m-%d") + ".jsonl").c_str());
        std::string raw;
        while (in.is_open() && std::getline(in, raw))
        {
            try
            {
                LLSD ln = parseJson(raw);
                if (ln["t"].asReal() >= cutoff && ln["region"].asString() == mRegion)
                {
                    addEntry(ln["n"].asString(), ln["m"].asString(), ln["t"].asReal(), ln["me"].asBoolean(), ln["obj"].asBoolean());
                }
            }
            catch (const std::exception&) {}
        }
    }
    mSuppress = false;
    mAlert = Alert();
}

std::string FSRPAssist::profilePath(const std::string& pid) const
{
    if (!isHexId(pid, 12)) throw std::runtime_error("Bad profile id.");
    return gDirUtilp->add(gDirUtilp->add(dataDir(), "profiles"), pid + ".json");
}

void FSRPAssist::writeProfile(const LLSD& p) const
{
    writeJsonFile(profilePath(p["id"].asString()), p);
}

// ============================================================================ scene

void FSRPAssist::resetScene()
{
    mEntries.clear();
    mPostedSince.clear();
    mHasMyPost = false;
    mLastMyPost = 0.0;
    mRoundAlerted = false;
    mAlert = Alert();
    mThread = LLSD::emptyArray();
    mDisplay.clear();
    mDraftSeq = 0;
    mLastDraftActivity = 0.0;
    mSceneStart = nowSecs();
    mHighlights.clear();
    mHlPending.clear();
    mPendingSends.clear();
}

void FSRPAssist::newScene()
{
    resetScene();
    notify(CHANGED_ALL);
}

std::vector<std::pair<size_t, size_t>> FSRPAssist::mentionSpans(const std::string& text) const
{
    std::vector<std::pair<size_t, size_t>> spans;
    if (!mAliasRe || text.empty()) return spans;
    try
    {
        for (std::sregex_iterator it(text.begin(), text.end(), *mAliasRe), end; it != end; ++it)
        {
            const size_t start = (size_t)it->position(0);
            const size_t len = (size_t)it->length(0);
            if (len > 0) spans.emplace_back(start, start + len);
        }
    }
    catch (const std::regex_error&) { spans.clear(); }
    return spans;
}

void FSRPAssist::ackAlert()
{
    mAlert = Alert();
    notify(CHANGED_ALERT);
}

void FSRPAssist::onNearbyChat(const LLSD& chat)
{
    if (!gSavedSettings.getBOOL("RPAssistEnabled")) return;
    const S32 type = chat["chat_type"].asInteger();
    const S32 source = chat["source"].asInteger();
    if (type != CHAT_TYPE_NORMAL && type != CHAT_TYPE_WHISPER && type != CHAT_TYPE_SHOUT) return;
    if (source != CHAT_SOURCE_AGENT && source != CHAT_SOURCE_OBJECT) return;

    // keep the region current before deciding which scene this belongs to
    if (LLViewerRegion* region = gAgent.getRegion()) setRegion(region->getName());
    if (!mRpActive) return;     // not roleplaying in this region: ordinary chat is left alone

    const LLUUID from_id = chat["from_id"].asUUID();
    const bool is_obj = source == CHAT_SOURCE_OBJECT;
    bool me = from_id == gAgentID;
    if (is_obj)
    {
        if (LLViewerObject* obj = gObjectList.findObject(from_id)) me = obj->permYouOwner();
    }

    // the avatar behind the post: the speaker, or the wearer of a titler or other attachment
    LLUUID agent = is_obj ? LLUUID::null : from_id;
    if (is_obj)
    {
        if (LLViewerObject* obj = gObjectList.findObject(from_id))
        {
            if (LLVOAvatar* av = obj->getAvatar()) agent = av->getID();
        }
    }

    const F32 max_dist = gSavedSettings.getF32("RPAssistMaxDistance");
    if (!me && max_dist > 0.f)
    {
        const F64 d = distanceTo(from_id);
        if (d > max_dist) return;
    }

    std::string name = chat["from"].asString();
    if (!is_obj)
    {
        LLAvatarName av_name;
        if (LLAvatarNameCache::get(from_id, &av_name)) name = av_name.getDisplayName();
    }

    std::string text = chat["message"].asString();
    if (chat["chat_style"].asInteger() == CHAT_STYLE_IRC && !startsWith(text, "/me")) text = "/me" + text;

    // an in-world post we sent through the titler has come back: it's confirmed
    if (me)
    {
        for (auto it = mPendingSends.begin(); it != mPendingSends.end(); ++it)
        {
            if (trimmed(it->text) == trimmed(text))
            {
                mPendingSends.erase(it);
                break;
            }
        }
    }

    const S32 before = mSeq;
    addEntry(name, text, nowSecs(), me, is_obj, agent);
    if (mSeq != before && !mEntries.empty()) chatlogAppend(mEntries.back());
}

void FSRPAssist::addEntry(const std::string& speaker_in, const std::string& msg, F64 ts, bool me, bool obj, const LLUUID& agent)
{
    if (trimmed(msg).empty()) return;
    std::string speaker = trimmed(speaker_in);
    if (speaker.empty()) speaker = "(scene)";

    Entry e;
    e.text = msg;
    if (startsWith(msg, "/me"))
    {
        e.emote = true;
        e.text = msg.substr(3);
        if (!startsWith(e.text, "'")) LLStringUtil::trimHead(e.text);
    }
    e.seq = ++mSeq;
    e.ts = ts;
    e.speaker = speaker;
    e.me = me;
    e.obj = obj;
    e.agent = me ? gAgentID : agent;
    e.ooc = std::any_of(mOocRes.begin(), mOocRes.end(), [&](const std::regex& r) { return std::regex_search(e.text, r); });

    mEntries.push_back(e);
    while (mEntries.size() > MAX_ENTRIES) mEntries.pop_front();
    evaluate(mEntries.back());
    maybeWatch(mEntries.back());

    // test mode: a scene partner answers after each of your posts
    if (me && !e.ooc && !mSuppress && mTestMode && gSavedSettings.getBOOL("RPAssistTestAutoReply"))
    {
        if (mNpcRunning) mNpcAgain = true;
        else runPartnerReply(mTestPartners, "", "", 1, false, gSavedSettings.getBOOL("RPAssistTestShowInChat"));
    }
    notify(CHANGED_SCENE);
}

void FSRPAssist::evaluate(const Entry& e)
{
    if (e.ooc) return;
    if (e.me)
    {
        mHasMyPost = true;
        mLastMyPost = e.ts;
        mPostedSince.clear();
        mRoundAlerted = false;
        if (mAlert.id) notify(CHANGED_ALERT);
        mAlert = Alert();
        return;
    }
    mPostedSince.insert(e.speaker);
    if (mAliasRe && std::regex_search(e.text, *mAliasRe))
    {
        raise(e.speaker + " mentioned " + mProfile["character_name"].asString(), e);
        return;
    }
    if (mHasMyPost && !mRoundAlerted)
    {
        std::set<std::string> active = activeParticipants(e.ts);
        if (!active.empty() && std::includes(mPostedSince.begin(), mPostedSince.end(), active.begin(), active.end()))
        {
            mRoundAlerted = true;
            raise("Everyone in the scene has posted since you. Your turn.", e);
        }
    }
}

void FSRPAssist::raise(const std::string& reason, const Entry& e)
{
    if (mSuppress || !mRpActive) return;
    mAlert.id = ++mAlertSeq;
    mAlert.reason = reason;
    mAlert.speaker = e.speaker;
    mAlert.time = hhmm(e.ts);
    if (gSavedSettings.getBOOL("RPAssistOpenOnAlert"))
    {
        LLFloaterReg::showInstance("fs_rpassist", LLSD(), false);
    }
    notify(CHANGED_ALERT);

    if (gSavedSettings.getBOOL("RPAssistAlertSound")) make_ui_sound("UISndAlert");
    if (gViewerWindow && gViewerWindow->getWindow() && !gFocusMgr.getAppHasFocus())
    {
        gViewerWindow->getWindow()->flashIcon(5.f);
    }
    LLNotificationsUtil::add("SystemMessageTip", LLSD().with("MESSAGE", "RP Assist: " + reason));
}

std::set<std::string> FSRPAssist::activeParticipants(F64 now) const
{
    std::set<std::string> out;
    const F64 since = now - ACTIVE_SECS;
    for (const Entry& e : mEntries)
    {
        if (!e.me && !e.ooc && e.ts >= since) out.insert(e.speaker);
    }
    return out;
}

std::vector<const FSRPAssist::Entry*> FSRPAssist::windowEntries() const
{
    const F64 cutoff = llmax(nowSecs() - SCENE_WINDOW_SECS, mSceneStart - 1.0);
    std::vector<const Entry*> out;
    for (const Entry& e : mEntries)
    {
        if (e.ts >= cutoff) out.push_back(&e);
    }
    return out;
}

// static
std::string FSRPAssist::formatEntry(const Entry& e, bool with_time)
{
    std::string who = e.me ? "(you) " + e.speaker : e.speaker;
    std::string sep = !e.emote ? ": " : (startsWith(e.text, "'") ? "" : " ");
    return (with_time ? "[" + hhmm(e.ts) + "] " : std::string()) + who + sep + e.text;
}

std::string FSRPAssist::transcript(S32 since_seq) const
{
    std::vector<std::string> lines;
    for (const Entry* e : windowEntries())
    {
        if (!e->ooc && e->seq > since_seq) lines.push_back(formatEntry(*e));
    }
    return join(lines, "\n");
}

std::vector<FSRPAssist::RosterRow> FSRPAssist::roster() const
{
    const F64 now = nowSecs();
    const F64 since = llmax(now - ACTIVE_SECS, mSceneStart - 1.0);
    const std::string ME = "\x01me";
    std::map<std::string, RosterRow> rows;
    for (const Entry& e : mEntries)
    {
        if (e.ooc || e.ts < since) continue;
        RosterRow& r = rows[e.me ? ME : e.speaker];
        r.name = e.speaker;
        r.me = e.me;
        r.last_post = e.ts;
        ++r.posts;
        if (e.agent.notNull()) r.agent = e.agent;
    }
    // you, even before your first post of the scene
    if (mRpActive && mProfile.isMap() && !rows.count(ME))
    {
        RosterRow& r = rows[ME];
        r.me = true;
    }
    std::vector<RosterRow> out;
    for (auto& kv : rows)
    {
        RosterRow r = kv.second;
        if (r.me)
        {
            r.agent = gAgentID;
            if (mProfile.isMap())
            {
                r.name = mProfile["character_name"].asString();
                if (r.name.empty()) r.name = mProfile["label"].asString();
            }
            if (r.name.empty()) r.name = "You";
        }
        else
        {
            r.posted_since = mHasMyPost && mPostedSince.count(r.name) > 0;
            if (r.agent.notNull())
            {
                if (LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(gObjectList.findObject(r.agent))) r.typing = av->isTyping();
            }
        }
        out.push_back(r);
    }
    std::stable_sort(out.begin(), out.end(), [](const RosterRow& a, const RosterRow& b) { return a.last_post < b.last_post; });
    if (out.size() > 1) out.front().next = true;
    return out;
}

// static
void FSRPAssist::lengthInfo(const std::string& text_in, S32& bytes, S32& parts, S32& limit)
{
    const std::string text = trimmed(text_in);
    bytes = (S32)text.size();
    parts = text.empty() ? 0 : 1;
    limit = 1023;
    if (text.empty()) return;

    // RP channels: counted the way the titler will send them
    if (gSavedSettings.getBOOL("RPAssistChatterEnabled") && gSavedSettings.getString("RPAssistPostVia") != "avatar"
        && text.size() > 1 && text[0] == '/' && std::isdigit((unsigned char)text[1]))
    {
        size_t d = 1;
        while (d < text.size() && std::isdigit((unsigned char)text[d])) ++d;
        S32 channel = -1;
        try { channel = std::stoi(text.substr(1, d - 1)); } catch (...) {}
        const S32 emote_ch = gSavedSettings.getS32("RPAssistEmoteChannel");
        const S32 scene_ch = gSavedSettings.getS32("RPAssistNarrateChannel");
        const S32 npc_ch   = gSavedSettings.getS32("RPAssistNpcChannel");
        if ((d == text.size() || text[d] == ' ') && channel > 0
            && (channel == emote_ch || channel == scene_ch || channel == npc_ch))
        {
            std::string body = trimmed(text.substr(d));
            if (channel == npc_ch)
            {
                const size_t colon = body.find(':');
                if (colon != std::string::npos && colon > 0 && colon <= 40) body = trimmed(body.substr(colon + 1));
            }
            bytes = (S32)body.size();
            if (body.empty())
            {
                parts = 0;
                return;
            }
            const bool quoted = channel != scene_ch && (startsWith(body, "\"") || startsWith(body, "\xE2\x80\x9C"));
            if (quoted)
            {
                limit = (S32)SAY_LIMIT;
                parts = (S32)splitBytes(body, SAY_LIMIT).size();
            }
            else
            {
                limit = (S32)SAY_LIMIT - 14;
                parts = (S32)splitBytes("/me " + body, SAY_LIMIT - 10).size();
            }
            return;
        }
    }

    // ordinary chat: Firestorm splits it into 1023-byte lines at a space
    S32 n = 0;
    size_t pos = 0;
    const size_t lim = 1023;
    while (pos < text.size())
    {
        size_t len = llmin(lim, text.size() - pos);
        if (pos + len < text.size())
        {
            const size_t sp = text.rfind(' ', pos + len);
            if (sp != std::string::npos && sp > pos) len = sp - pos;
        }
        pos += len;
        while (pos < text.size() && text[pos] == ' ') ++pos;
        ++n;
    }
    parts = n;
}

// static
void FSRPAssist::onChatBarKeystroke(LLUICtrl* source)
{
    if (!source) return;
    std::string text;
    if (LLChatEntry* entry = dynamic_cast<LLChatEntry*>(source)) text = entry->getText();
    else if (LLLineEditor* line = dynamic_cast<LLLineEditor*>(source)) text = line->getText();
    else return;

    S32 bytes = 0, parts = 0, limit = 1023;
    lengthInfo(text, bytes, parts, limit);
    const bool rp = instanceExists() && instance().rpActive();
    const bool show = gSavedSettings.getBOOL("RPAssistLengthCounter") && bytes > 0 && (rp || parts > 1 || bytes > 600);

    LLTextBox* box = source->findChild<LLTextBox>("meltonian_len", false);
    if (!show)
    {
        if (box) box->setVisible(false);
        return;
    }
    if (!box)
    {
        const LLRect r = source->getLocalRect();
        LLTextBox::Params p;
        p.name("meltonian_len");
        p.rect(LLRect(r.getWidth() - 132, 16, r.getWidth() - 6, 2));
        p.follows.flags(FOLLOWS_RIGHT | FOLLOWS_BOTTOM);
        p.font(LLFontGL::getFontSansSerifSmall());
        p.mouse_opaque(false);
        p.use_ellipses(false);
        box = LLUICtrlFactory::create<LLTextBox>(p);
        box->setHAlign(LLFontGL::RIGHT);
        source->addChild(box);
    }
    box->setText(parts > 1 ? llformat("%d bytes, %d parts", bytes, parts) : llformat("%d / %d", bytes, limit));
    box->setColor(parts > 1 ? LLColor4(1.f, 0.72f, 0.3f, 0.9f) : LLColor4(0.65f, 0.75f, 0.8f, 0.7f));
    box->setVisible(true);
}

void FSRPAssist::setRegion(const std::string& region)
{
    if (region.empty() || region == mRegion) return;
    mRegion = region;
    if (gSavedSettings.getBOOL("RPAssistNewSceneOnRegionChange")) resetScene();
    refreshProfile();
    saveState();
    LL_INFOS("RPAssist") << "Region: " << region << " -> profile: "
                         << (mProfile.isMap() ? mProfile["label"].asString() : std::string("none")) << LL_ENDL;
    notify(CHANGED_ALL);
}

// ============================================================================ characters

std::vector<LLSD> FSRPAssist::listProfiles() const
{
    std::vector<LLSD> out;
    const std::string dir = gDirUtilp->add(dataDir(), "profiles");
    for (const std::string& f : gDirUtilp->getFilesInDir(dir))
    {
        if (f.size() != 17 || f.substr(12) != ".json") continue;
        LLSD p = readJsonFile(gDirUtilp->add(dir, f));
        if (p.isMap() && p.has("id")) out.push_back(p);
    }
    std::sort(out.begin(), out.end(), [](const LLSD& a, const LLSD& b)
    {
        return lower(a["label"].asString()) < lower(b["label"].asString());
    });
    return out;
}

LLSD FSRPAssist::getProfile(const std::string& pid) const
{
    if (!isHexId(pid, 12)) return LLSD();
    LLSD p = readJsonFile(profilePath(pid));
    return p.isMap() ? p : LLSD();
}

void FSRPAssist::refreshProfile()
{
    LLSD p;
    if (!mManualPid.empty())
    {
        p = getProfile(mManualPid);
        if (!p.isMap()) mManualPid.clear();
    }
    const LLSD by_region = profileForRegion(mRegion);
    if (!p.isMap()) p = by_region;
    const std::string old_id = mProfile.isMap() ? mProfile["id"].asString() : "";
    mProfile = p;

    const std::string r = lower(trimmed(mRegion));
    if (mRpOn.count(r)) mRpActive = true;
    else if (mRpOff.count(r)) mRpActive = false;
    else mRpActive = by_region.isMap();

    std::vector<std::string> names;
    if (p.isMap())
    {
        const std::string full = trimmed(p["character_name"].asString());
        if (!full.empty()) names.push_back(full);
        // people usually write just the first name: count it too, if it's a real name and not a title
        const size_t sp = full.find(' ');
        if (sp != std::string::npos)
        {
            const std::string first = full.substr(0, sp);
            static const std::set<std::string> titles = { "ser", "sir", "lady", "lord", "dame", "dr", "dr.", "mr", "mr.", "mrs",
                                                          "mrs.", "ms", "ms.", "miss", "captain", "the", "maester", "prince", "princess" };
            if (first.size() >= 3 && !titles.count(lower(first))) names.push_back(first);
        }
        for (const std::string& a : fromArray(p["aliases"])) names.push_back(a);
    }
    mAliasRe.reset();
    if (!names.empty())
    {
        std::vector<std::string> esc;
        for (const auto& n : names) esc.push_back(regexEscape(n));
        try
        {
            mAliasRe = std::make_unique<std::regex>("\\b(" + join(esc, "|") + ")\\b",
                                                    std::regex_constants::ECMAScript | std::regex_constants::icase);
        }
        catch (const std::regex_error&) {}
    }
    const std::string new_id = p.isMap() ? p["id"].asString() : "";
    if (old_id != new_id)
    {
        mThread = LLSD::emptyArray();
        mDisplay.clear();
    }
}

LLSD FSRPAssist::createTestCharacter(const std::string& name_in)
{
    if (mRegion.empty()) return LLSD();
    std::string name = trimmed(name_in);
    if (name.empty()) name = "Test Character";

    LLSD fields;
    for (const LLSD& p : listProfiles())
    {
        if (p["temp"].asBoolean() && lower(join(fromArray(p["regions"]), "\n")) == lower(mRegion))
        {
            fields["id"] = p["id"].asString();      // reuse this region's test character
            break;
        }
    }
    fields["label"] = "Test: " + mRegion;
    fields["character_name"] = name;
    fields["aliases"] = "";
    fields["regions"] = mRegion;
    fields["default_length"] = "short";
    fields["num_options"] = 3;
    fields["style_notes"] = "Casual test scene. Third-person emotes in present tense, short and easy to answer.";
    fields["notes"] = "A temporary character for trying out RP Assist. A friendly traveller passing through with no "
                      "fixed backstory; keep things light and make up small details as needed.";
    fields["titler_title"] = "Testing RP Assist";
    fields["titler_lines"] = "";
    LLSD p = saveProfile(fields);

    // mark it as a test character so it's easy to find and delete later
    p["temp"] = true;
    writeProfile(p);
    selectProfile(p["id"].asString());      // also turns RP on here
    return p;
}

LLSD FSRPAssist::profileForRegion(const std::string& region) const
{
    const std::string r = lower(trimmed(region));
    if (r.empty()) return LLSD();
    for (const LLSD& cand : listProfiles())
    {
        for (const std::string& reg : fromArray(cand["regions"]))
        {
            if (lower(trimmed(reg)) == r) return cand;
        }
    }
    return LLSD();
}

void FSRPAssist::setRpHere(bool on)
{
    const std::string r = lower(trimmed(mRegion));
    if (r.empty()) return;
    mRpOn.erase(r);
    mRpOff.erase(r);
    const bool default_on = profileForRegion(mRegion).isMap();
    if (on != default_on) (on ? mRpOn : mRpOff).insert(r);
    mRpActive = on;
    if (!on)
    {
        mAlert = Alert();
        mHlPending.clear();
        if (mTyping)
        {
            gAgent.stopTyping();
            mTyping = false;
        }
        if (gSavedSettings.getBOOL("RPAssistTitlerSync")) linkSay("RPA0");   // clears the titler's "writing"
    }
    else
    {
        mSceneStart = nowSecs();
        syncTitler(true);
    }
    saveState();
    LL_INFOS("RPAssist") << "RP " << (on ? "on" : "off") << " in " << mRegion << LL_ENDL;
    notify(CHANGED_ALL);
}

void FSRPAssist::selectProfile(const std::string& pid)
{
    mManualPid = pid;
    refreshProfile();
    if (!pid.empty() && !mRpActive) setRpHere(true);   // choosing a character here means you're roleplaying here
    saveState();
    syncTitler(true);
    notify(CHANGED_ALL);

    // picking a character puts on its default look, when it has one
    if (!pid.empty() && mProfile.isMap() && gSavedSettings.getBOOL("RPAssistWearDefaultLook"))
    {
        FSRPLooks::Look look;
        if (FSRPLooks::instance().findByFolder(mProfile["default_look"].asString(), look) && !look.addon)
        {
            FSRPLooks::instance().wear(look);
        }
    }
}

bool FSRPAssist::wearLook(const std::string& outfit_id, bool add_only)
{
    bool loading = false;
    for (const FSRPLooks::Look& look : FSRPLooks::instance().allOutfits(loading))
    {
        if (look.id.asString() != outfit_id) continue;
        const bool ok = (add_only || look.addon) ? FSRPLooks::instance().add(look) : FSRPLooks::instance().wear(look);
        if (ok && !look.addon && !add_only && mProfile.isMap())
        {
            LLSD p = getProfile(mProfile["id"].asString());
            if (p.isMap())
            {
                p["last_look"] = look.folder;
                writeProfile(p);
            }
        }
        return ok;
    }
    return false;
}

void FSRPAssist::setLookPrefs(const std::string& pid, const LLSD& prefs)
{
    LLSD fields = LLSD::emptyMap();
    fields["id"] = pid;
    for (const char* k : { "outfit_tag", "outfit_name", "default_look" })
    {
        if (prefs.has(k)) fields[k] = prefs[k];
    }
    saveProfile(fields);
}

LLSD FSRPAssist::saveProfile(const LLSD& fields)
{
    LLSD p;
    const std::string pid = fields["id"].asString();
    if (!pid.empty()) p = getProfile(pid);
    if (!p.isMap())
    {
        p = LLSD::emptyMap();
        p["id"] = newId(12);
        p["sources"] = LLSD::emptyArray();
        p["created"] = nowSecs();
        p["default_length"] = "medium";
        p["num_options"] = 3;
    }
    for (const char* k : { "label", "character_name", "style_notes", "notes", "default_length", "titler_title", "titler_lines",
                           "outfit_tag", "outfit_name", "default_look", "last_look" })
    {
        if (fields.has(k)) p[k] = trimmed(fields[k].asString());
    }
    for (const char* k : { "aliases", "regions" })
    {
        if (fields.has(k)) p[k] = toArray(fromArray(fields[k]));
    }
    if (fields.has("num_options")) p["num_options"] = llclamp(fields["num_options"].asInteger(), 1, 5);
    if (p["label"].asString().empty())
    {
        p["label"] = p["character_name"].asString().empty() ? std::string("Unnamed character") : p["character_name"].asString();
    }
    p["updated"] = nowSecs();
    writeProfile(p);
    refreshProfile();
    syncTitler(true);
    notify(CHANGED_PROFILES | CHANGED_SCENE);
    return p;
}

void FSRPAssist::deleteProfile(const std::string& pid)
{
    LLFile::remove(profilePath(pid));
    if (mManualPid == pid) mManualPid.clear();
    refreshProfile();
    saveState();
    notify(CHANGED_ALL);
}

S32 FSRPAssist::importProfiles(const std::vector<std::string>& paths, std::string& report)
{
    S32 count = 0;
    std::vector<std::string> problems;
    for (const std::string& path : paths)
    {
        LLSD p = readJsonFile(path);
        if (!p.isMap() || (!p.has("character_name") && !p.has("label")))
        {
            problems.push_back(gDirUtilp->getBaseFileName(path) + " isn't an RP Assist profile");
            continue;
        }
        if (!isHexId(p["id"].asString(), 12)) p["id"] = newId(12);
        if (!p["sources"].isArray()) p["sources"] = LLSD::emptyArray();
        writeProfile(p);
        ++count;
    }
    report = llformat("Imported %d character(s).", count);
    if (!problems.empty()) report += " " + join(problems, "; ") + ".";
    refreshProfile();
    notify(CHANGED_ALL);
    return count;
}

void FSRPAssist::addSourceText(const std::string& pid, const std::string& title, const std::string& text)
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) throw std::runtime_error("Profile not found.");
    const std::string clean = tidy(text);
    if (clean.empty()) throw std::runtime_error("Nothing to add.");
    LLSD src;
    src["id"] = newId(8);
    src["type"] = "paste";
    src["title"] = trimmed(title).empty() ? std::string("Pasted notes") : trimmed(title);
    src["url"] = "";
    src["text"] = clean;
    src["error"] = "";
    src["updated"] = nowSecs();
    p["sources"].append(src);
    writeProfile(p);
    refreshProfile();
    notify(CHANGED_PROFILES);
}

void FSRPAssist::addSourceFile(const std::string& pid, const std::string& path)
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) throw std::runtime_error("Profile not found.");
    const std::string filename = gDirUtilp->getBaseFileName(path);
    const std::string ext = lower(gDirUtilp->getExtension(path));
    std::string data = readFileBytes(path, 10 * 1024 * 1024);
    std::string text;
    if (ext == "html" || ext == "htm")
    {
        text = htmlToText(decodeBytes(data));
    }
    else if (ext.empty() || ext == "txt" || ext == "md" || ext == "markdown" || ext == "text" || ext == "csv" || ext == "json" || ext == "rtf")
    {
        text = tidy(decodeBytes(data));
    }
    else
    {
        throw std::runtime_error("Unsupported file type ." + ext + ". Use txt, md or html; for docx or pdf, "
                                 "open it, copy the text and use Add pasted text.");
    }
    LLSD src;
    src["id"] = newId(8);
    src["type"] = "file";
    src["title"] = filename;
    src["filename"] = filename;
    src["url"] = "";
    src["text"] = text;
    src["error"] = text.empty() ? std::string("No text found in the file.") : std::string();
    src["updated"] = nowSecs();
    p["sources"].append(src);
    writeProfile(p);
    refreshProfile();
    notify(CHANGED_PROFILES);
}

namespace
{
    // Fetch a page as text (coroutine). cb(ok, text-or-error).
    void fetchUrlText(const std::string& url, FSRPAssist::result_cb_t cb)
    {
        std::string lowered = lower(url);
        if (!startsWith(lowered, "http://") && !startsWith(lowered, "https://"))
        {
            cb(false, "URL must start with http:// or https://");
            return;
        }
        const std::string real = rewriteUrl(url);
        LLCoros::instance().launch("RPAssistFetch", [real, cb]()
        {
            auto adapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("RPAssistFetch", LLCore::HttpRequest::DEFAULT_POLICY_ID);
            LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
            LLCore::HttpOptions::ptr_t options = std::make_shared<LLCore::HttpOptions>();
            options->setTimeout(30);
            options->setTransferTimeout(60);
            options->setFollowRedirects(true);
            LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
            headers->append("User-Agent", "Mozilla/5.0 (RP Assist character-sheet fetcher)");
            headers->append("Accept", "text/html,text/plain;q=0.9,*/*;q=0.5");

            LLSD result = adapter->getRawAndSuspend(request, real, options, headers);
            if (LLApp::isExiting() || !FSRPAssist::instanceExists()) return;

            LLSD http = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
            LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(http);
            if (!status)
            {
                cb(false, "Couldn't fetch the page (" + status.toString() + ").");
                return;
            }
            const LLSD::Binary& raw = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
            if (raw.size() > MAX_FETCH_BYTES)
            {
                cb(false, "Page is larger than 5 MB.");
                return;
            }
            std::string body(raw.begin(), raw.end());
            std::string head = lower(body.substr(0, 512));
            std::string text;
            if (startsWith(body, "%PDF"))
            {
                cb(false, "That's a PDF. Open it, copy the text and use Add pasted text.");
                return;
            }
            if (head.find("<!doctype") != std::string::npos || head.find("<html") != std::string::npos
                || lower(body.substr(0, 4096)).find("<body") != std::string::npos)
            {
                text = htmlToText(decodeBytes(body));
            }
            else
            {
                text = tidy(decodeBytes(body));
            }
            if (text.size() < 200)
            {
                cb(false, "Fetched almost no text. The page may need a login or JavaScript; paste its contents instead.");
                return;
            }
            cb(true, text);
        });
    }
}

void FSRPAssist::addSourceUrl(const std::string& pid, const std::string& url, const std::string& title, result_cb_t cb)
{
    if (!getProfile(pid).isMap())
    {
        cb(false, "Profile not found.");
        return;
    }
    const std::string u = trimmed(url);
    const std::string t = trimmed(title);
    fetchUrlText(u, [this, pid, u, t, cb](bool ok, const std::string& text)
    {
        LLSD p = getProfile(pid);   // re-read: it may have been edited while fetching
        if (!p.isMap())
        {
            cb(false, "Profile was deleted.");
            return;
        }
        LLSD src;
        src["id"] = newId(8);
        src["type"] = "url";
        src["title"] = t.empty() ? u : t;
        src["url"] = u;
        src["text"] = ok ? text : std::string();
        src["error"] = ok ? std::string() : text;
        src["updated"] = nowSecs();
        p["sources"].append(src);
        writeProfile(p);
        refreshProfile();
        notify(CHANGED_PROFILES);
        cb(ok, ok ? llformat("Added %d characters of text.", (S32)text.size()) : text);
    });
}

void FSRPAssist::refreshSource(const std::string& pid, const std::string& sid, result_cb_t cb)
{
    LLSD p = getProfile(pid);
    std::string url;
    for (const auto& s : llsd::inArray(p["sources"]))
    {
        if (s["id"].asString() == sid && s["type"].asString() == "url") url = s["url"].asString();
    }
    if (url.empty())
    {
        cb(false, "Only URL sources can be refreshed.");
        return;
    }
    fetchUrlText(url, [this, pid, sid, cb](bool ok, const std::string& text)
    {
        LLSD p = getProfile(pid);
        if (!p.isMap()) return;
        LLSD sources = LLSD::emptyArray();
        for (const auto& s : llsd::inArray(p["sources"]))
        {
            LLSD src = s;
            if (src["id"].asString() == sid)
            {
                if (ok) src["text"] = text;
                src["error"] = ok ? std::string() : text;
                src["updated"] = nowSecs();
            }
            sources.append(src);
        }
        p["sources"] = sources;
        writeProfile(p);
        refreshProfile();
        notify(CHANGED_PROFILES);
        cb(ok, ok ? std::string("Refreshed.") : text);
    });
}

void FSRPAssist::updateSourceText(const std::string& pid, const std::string& sid, const std::string& text)
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) return;
    LLSD sources = LLSD::emptyArray();
    for (const auto& s : llsd::inArray(p["sources"]))
    {
        LLSD src = s;
        if (src["id"].asString() == sid)
        {
            src["text"] = tidy(text);
            src["error"] = "";
            src["updated"] = nowSecs();
        }
        sources.append(src);
    }
    p["sources"] = sources;
    writeProfile(p);
    refreshProfile();
    notify(CHANGED_PROFILES);
}

void FSRPAssist::removeSource(const std::string& pid, const std::string& sid)
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) return;
    LLSD sources = LLSD::emptyArray();
    for (const auto& s : llsd::inArray(p["sources"]))
    {
        if (s["id"].asString() != sid) sources.append(s);
    }
    p["sources"] = sources;
    writeProfile(p);
    refreshProfile();
    notify(CHANGED_PROFILES);
}

// ============================================================================ Claude

std::string FSRPAssist::apiKey() const
{
    if (!gSecAPIHandler) return "";
    try
    {
        return gSecAPIHandler->getProtectedData(KEY_STORE_TYPE, keyStoreId(provider())).asString();
    }
    catch (...)
    {
        return "";
    }
}

bool FSRPAssist::hasApiKey() const
{
    // a local server (Ollama, LM Studio) needs no key, only its address
    if (provider() == "custom") return !gSavedSettings.getString("RPAssistCustomURL").empty();
    return !apiKey().empty();
}

// static
std::string FSRPAssist::provider()
{
    static const std::set<std::string> known = { "anthropic", "openai", "gemini", "openrouter", "custom" };
    const std::string p = gSavedSettings.getString("RPAssistProvider");
    return known.count(p) ? p : std::string("anthropic");
}

// static
std::string FSRPAssist::providerLabel(const std::string& p)
{
    if (p == "openai")     return "OpenAI";
    if (p == "gemini")     return "Google Gemini";
    if (p == "openrouter") return "OpenRouter";
    if (p == "custom")     return "your AI server";
    return "Anthropic";
}

// static
std::string FSRPAssist::modelSettingFor(const std::string& p)
{
    if (p == "openai")     return "RPAssistModelOpenAI";
    if (p == "gemini")     return "RPAssistModelGemini";
    if (p == "openrouter") return "RPAssistModelOpenRouter";
    if (p == "custom")     return "RPAssistModelCustom";
    return "RPAssistModel";
}

void FSRPAssist::setApiKey(const std::string& key)
{
    if (!gSecAPIHandler) return;
    gSecAPIHandler->setProtectedData(KEY_STORE_TYPE, keyStoreId(provider()), LLSD(trimmed(key)));
    notify(CHANGED_STATUS);
}

void FSRPAssist::clearApiKey()
{
    if (!gSecAPIHandler) return;
    gSecAPIHandler->deleteProtectedData(KEY_STORE_TYPE, keyStoreId(provider()));
    notify(CHANGED_STATUS);
}

void FSRPAssist::callClaude(const LLSD& system, const LLSD& messages, S32 max_tokens, result_cb_t done)
{
    if (provider() != "anthropic")
    {
        callOtherAI(system, messages, max_tokens, done);
        return;
    }
    const std::string key = apiKey();
    if (key.empty())
    {
        done(false, "No Anthropic API key. Add it on the Settings tab.");
        return;
    }
    LLSD body;
    body["model"] = gSavedSettings.getString("RPAssistModel");
    body["max_tokens"] = max_tokens;
    body["system"] = system;
    body["messages"] = messages;
    const std::string json = toJson(body);

    LLCoros::instance().launch("RPAssistClaude", [key, json, done]()
    {
        auto adapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("RPAssistClaude", LLCore::HttpRequest::DEFAULT_POLICY_ID);
        LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
        LLCore::HttpOptions::ptr_t options = std::make_shared<LLCore::HttpOptions>();
        options->setTimeout(180);
        options->setTransferTimeout(180);
        options->setRetries(0);
        LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
        headers->append("x-api-key", key);
        headers->append("anthropic-version", "2023-06-01");
        headers->append("Content-Type", "application/json");
        headers->append("Accept", "application/json");
        LLCore::BufferArray::ptr_t rawbody(new LLCore::BufferArray);
        rawbody->append(json.data(), json.size());

        LLSD result = adapter->postRawAndSuspend(request, ANTHROPIC_URL, rawbody, options, headers);
        if (LLApp::isExiting() || !FSRPAssist::instanceExists()) return;

        LLSD http = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
        const S32 code = httpCode(result);
        const std::string resp = httpBody(result);
        LLSD parsed;
        try
        {
            if (!resp.empty()) parsed = parseJson(resp);
        }
        catch (const std::exception&) {}

        if (code != 200)
        {
            std::string msg = parsed["error"]["message"].asString();
            if (code == 401)
            {
                msg = "Anthropic rejected the API key" + (msg.empty() ? std::string(".") : " (" + msg + ").");
                if (key.rfind("sk-ant-api", 0) != 0)
                    msg += " Use an API key from console.anthropic.com; it starts with sk-ant-api. Claude app or Claude Code sign-in tokens don't work here.";
                else
                    msg += " Check it on the Settings tab: it may have been revoked, or the workspace may have no credit.";
            }
            else if (code == 429) msg = "Rate limited by Anthropic; wait a moment and try again." + (msg.empty() ? "" : " (" + msg + ")");
            else if (code == 529) msg = "Claude is overloaded right now; try again shortly.";
            else if (msg.empty()) msg = llformat("Request failed (HTTP %d). ", code) + LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(http).toString();
            done(false, msg);
            return;
        }
        std::string text;
        for (const auto& block : llsd::inArray(parsed["content"]))
        {
            if (block["type"].asString() == "text") text += block["text"].asString();
        }
        if (text.empty())
        {
            done(false, "Claude returned no text.");
            return;
        }
        done(true, text);
    });
}

// Every AI feature goes through callClaude(); other services are reached here.
// OpenAI: Responses API. Gemini, OpenRouter and local servers: OpenAI-style chat completions.
void FSRPAssist::callOtherAI(const LLSD& system, const LLSD& messages, S32 max_tokens, result_cb_t done)
{
    const std::string p = provider();
    const std::string label = providerLabel(p);
    const std::string key = apiKey();
    const std::string model = trimmed(gSavedSettings.getString(modelSettingFor(p)));
    if (key.empty() && p != "custom")
    {
        done(false, "No " + label + " API key. Add it on the Settings tab.");
        return;
    }
    if (model.empty())
    {
        done(false, "Choose a model for " + label + " on the Settings tab.");
        return;
    }

    const std::string sys = flattenText(system);
    std::vector<std::pair<std::string, std::string>> headers;
    if (!key.empty()) headers.emplace_back("Authorization", "Bearer " + key);
    // reasoning models spend part of the budget thinking before they answer
    const S32 budget = max_tokens + (max_tokens >= 256 ? 4000 : 1000);
    LLSD body;
    body["model"] = model;
    std::string url;

    if (p == "openai")
    {
        url = OPENAI_URL;
        body["instructions"] = sys;
        LLSD input = LLSD::emptyArray();
        for (const auto& m : llsd::inArray(messages))
        {
            input.append(LLSD().with("role", m["role"].asString()).with("content", flattenText(m["content"])));
        }
        body["input"] = input;
        body["max_output_tokens"] = budget;
        body["store"] = false;
    }
    else
    {
        if (p == "gemini") url = GEMINI_URL;
        else if (p == "openrouter")
        {
            url = OPENROUTER_URL;
            headers.emplace_back("X-Title", "Meltonian Viewer");
            headers.emplace_back("HTTP-Referer", "https://github.com/Meltonian/meltonian-viewer");
        }
        else
        {
            url = trimmed(gSavedSettings.getString("RPAssistCustomURL"));
            while (!url.empty() && url.back() == '/') url.pop_back();
            if (url.empty())
            {
                done(false, "Set your AI server's address on the Settings tab (for Ollama: http://localhost:11434/v1).");
                return;
            }
            if (url.size() < 17 || url.compare(url.size() - 17, 17, "/chat/completions") != 0) url += "/chat/completions";
        }
        LLSD msgs = LLSD::emptyArray();
        if (!sys.empty()) msgs.append(LLSD().with("role", "system").with("content", sys));
        for (const auto& m : llsd::inArray(messages))
        {
            msgs.append(LLSD().with("role", m["role"].asString()).with("content", flattenText(m["content"])));
        }
        body["messages"] = msgs;
        body["max_tokens"] = budget;
        if (p == "gemini") body["reasoning_effort"] = "low";
    }

    postJson("RPAssistAI", url, headers, toJson(body), [p, label, done](S32 code, const LLSD& parsed, const std::string& status)
    {
        if (code != 200)
        {
            std::string msg = errorMessage(parsed);
            if (code == 401 || code == 403) msg = "The " + label + " API key was rejected. Check it on the Settings tab." + (msg.empty() ? "" : " (" + msg + ")");
            else if (code == 429) msg = "Rate limited by " + label + "; wait a moment and try again." + (msg.empty() ? "" : " (" + msg + ")");
            else if (code == 404 && msg.empty()) msg = "Not found: check the model name" + std::string(p == "custom" ? " and the server address" : "") + " on the Settings tab.";
            else if (code == 0 && p == "custom") msg = "Couldn't reach your AI server. Is it running, and is the address right? (" + status + ")";
            else if (msg.empty()) msg = llformat("Request failed (HTTP %d). ", code) + status;
            done(false, msg);
            return;
        }
        std::string text;
        if (p == "openai")
        {
            text = parsed["output_text"].asString();
            if (text.empty())
            {
                for (const auto& item : llsd::inArray(parsed["output"]))
                {
                    if (item["type"].asString() != "message") continue;
                    for (const auto& c : llsd::inArray(item["content"]))
                    {
                        if (c["type"].asString() == "output_text") text += c["text"].asString();
                    }
                }
            }
        }
        else
        {
            text = flattenText(parsed["choices"][0]["message"]["content"]);
        }
        if (text.empty())
        {
            const std::string why = p == "openai" ? parsed["incomplete_details"]["reason"].asString()
                                                  : parsed["choices"][0]["finish_reason"].asString();
            done(false, label + " returned no text" + (why.empty() ? "." : " (" + why + "). Try a higher Max tokens on the Settings tab."));
            return;
        }
        done(true, text);
    });
}

void FSRPAssist::testApiKey(result_cb_t cb)
{
    LLSD messages = LLSD::emptyArray();
    messages.append(LLSD().with("role", "user").with("content", "Reply with the single word OK."));
    callClaude(LLSD("You are a connection test."), messages, 16, [cb](bool ok, const std::string& text)
    {
        cb(ok, ok ? providerLabel(provider()) + " works (" + trimmed(text).substr(0, 40) + ")." : text);
    });
}

LLSD FSRPAssist::dossierSystem(const LLSD& p) const
{
    std::vector<std::string> parts;
    std::string name = p["character_name"].asString();
    if (name.empty()) name = p["label"].asString();
    parts.push_back("CHARACTER: " + name);
    std::vector<std::string> aliases = fromArray(p["aliases"]);
    if (!aliases.empty()) parts.push_back("Also called: " + join(aliases, ", "));
    if (!p["style_notes"].asString().empty()) parts.push_back("POSTING STYLE FOR THIS SIM\n" + p["style_notes"].asString());
    if (!p["notes"].asString().empty()) parts.push_back("PLAYER NOTES\n" + p["notes"].asString());
    size_t budget = MAX_SOURCE_CHARS;
    for (const auto& s : llsd::inArray(p["sources"]))
    {
        std::string text = s["text"].asString();
        if (text.empty() || budget == 0) continue;
        if (text.size() > budget) text = text.substr(0, budget) + "\n[...truncated]";
        budget -= llmin(budget, text.size());
        std::string head = s["title"].asString().empty() ? std::string("Source") : s["title"].asString();
        if (!s["url"].asString().empty()) head += " (" + s["url"].asString() + ")";
        parts.push_back("=== SOURCE: " + head + " ===\n" + text);
    }
    LLSD system = LLSD::emptyArray();
    system.append(LLSD().with("type", "text").with("text", INSTRUCTIONS));
    system.append(LLSD().with("type", "text").with("text", join(parts, "\n\n"))
                        .with("cache_control", LLSD().with("type", "ephemeral")));
    return system;
}

LLSD FSRPAssist::npcSystem(const LLSD& p) const
{
    std::vector<std::string> parts;
    std::string name = p["character_name"].asString();
    if (name.empty()) name = p["label"].asString();
    parts.push_back("PLAYER'S CHARACTER (do not write for them): " + name);
    std::vector<std::string> aliases = fromArray(p["aliases"]);
    if (!aliases.empty()) parts.push_back("They may be addressed as: " + join(aliases, ", "));
    if (!p["style_notes"].asString().empty()) parts.push_back("POSTING STYLE FOR THIS SIM\n" + p["style_notes"].asString());
    size_t budget = MAX_NPC_SOURCE_CHARS;
    for (const auto& s : llsd::inArray(p["sources"]))
    {
        std::string text = s["text"].asString();
        if (text.empty() || budget == 0) continue;
        text = text.substr(0, budget);
        budget -= text.size();
        std::string head = s["title"].asString().empty() ? std::string("Source") : s["title"].asString();
        parts.push_back("=== BACKGROUND: " + head + " ===\n" + text);
    }
    LLSD system = LLSD::emptyArray();
    system.append(LLSD().with("type", "text").with("text", NPC_INSTRUCTIONS));
    system.append(LLSD().with("type", "text").with("text", join(parts, "\n\n"))
                        .with("cache_control", LLSD().with("type", "ephemeral")));
    return system;
}

// ============================================================================ character builder

// static
const std::vector<std::pair<std::string, std::string>>& FSRPAssist::sheetFields()
{
    static const std::vector<std::pair<std::string, std::string>> sFields = {
        { "name",          "Name" },
        { "aliases",       "Also called" },
        { "regions",       "Plays in (regions)" },
        { "setting",       "Setting" },
        { "species",       "Species / race" },
        { "age",           "Age" },
        { "gender",        "Gender / pronouns" },
        { "occupation",    "Occupation / role" },
        { "titler_title",  "Titler title" },
        { "appearance",    "Appearance" },
        { "personality",   "Personality" },
        { "voice",         "Speech and mannerisms" },
        { "background",    "Background" },
        { "goals",         "Goals and motivations" },
        { "relationships", "Relationships" },
        { "skills",        "Skills and abilities" },
        { "flaws",         "Flaws and quirks" },
        { "style",         "Posting style" },
    };
    return sFields;
}

// static
std::string FSRPAssist::formatSheet(const LLSD& sheet)
{
    std::string out = sheet["name"].asString().empty() ? std::string("Unnamed character") : sheet["name"].asString();
    out += "\n";
    for (const auto& f : sheetFields())
    {
        if (f.first == "name") continue;
        const std::string v = trimmed(sheet[f.first].asString());
        if (v.empty()) continue;
        const bool long_field = v.size() > 60 || v.find('\n') != std::string::npos;
        out += long_field ? "\n" + f.second + "\n" + v + "\n" : f.second + ": " + v + "\n";
    }
    return out;
}

LLSD FSRPAssist::sheetFor(const std::string& pid) const
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) return LLSD::emptyMap();
    if (p["sheet"].isMap()) return p["sheet"];
    // a character made before the builder: start the sheet from its RP fields
    LLSD s = LLSD::emptyMap();
    s["name"] = p["character_name"].asString();
    s["aliases"] = join(fromArray(p["aliases"]), ", ");
    s["regions"] = join(fromArray(p["regions"]), ", ");
    s["titler_title"] = p["titler_title"].asString();
    s["background"] = p["notes"].asString();
    s["style"] = p["style_notes"].asString();
    return s;
}

void FSRPAssist::developCharacter(const LLSD& sheet_in, const std::string& request, const std::string& lore_pid,
                                  std::function<void(bool, const LLSD&, const std::string&)> cb)
{
    if (mBuilderBusy)
    {
        cb(false, LLSD(), "Already working on the character.");
        return;
    }
    LLSD sheet = LLSD::emptyMap();
    for (const auto& f : sheetFields()) sheet[f.first] = sheet_in[f.first].asString();

    std::vector<std::string> lore;
    size_t budget = 100000;
    LLSD lp = lore_pid.empty() ? LLSD() : getProfile(lore_pid);
    if (lp.isMap())
    {
        for (const auto& s : llsd::inArray(lp["sources"]))
        {
            std::string text = s["text"].asString();
            if (text.empty() || budget == 0) continue;
            text = text.substr(0, budget);
            budget -= text.size();
            lore.push_back("=== " + (s["title"].asString().empty() ? std::string("Lore") : s["title"].asString()) + " ===\n" + text);
        }
        if (!lp["style_notes"].asString().empty()) lore.push_back("=== Posting style in this sim ===\n" + lp["style_notes"].asString());
    }

    LLSD system = LLSD::emptyArray();
    system.append(LLSD().with("type", "text").with("text", BUILDER_INSTRUCTIONS));
    if (!lore.empty())
    {
        system.append(LLSD().with("type", "text").with("text", "SETTING LORE\n\n" + join(lore, "\n\n"))
                            .with("cache_control", LLSD().with("type", "ephemeral")));
    }
    const std::string req = trimmed(request).empty()
        ? std::string("Fill in the empty fields and tighten what's there, keeping everything I wrote.")
        : trimmed(request);
    LLSD messages = LLSD::emptyArray();
    messages.append(LLSD().with("role", "user").with("content", "Character sheet so far:\n" + toJson(sheet) + "\n\nRequest: " + req));

    mBuilderBusy = true;
    setStatus("Claude is working on the character...");
    callClaude(system, messages, llmax(4000, gSavedSettings.getS32("RPAssistMaxTokens")),
        [this, sheet, cb](bool ok, const std::string& reply)
    {
        mBuilderBusy = false;
        if (!ok)
        {
            setStatus("Character builder: " + reply);
            cb(false, LLSD(), reply);
            return;
        }
        try
        {
            LLSD data = jsonObjectIn(reply);
            LLSD out = sheet;
            for (const auto& f : sheetFields())
            {
                if (data.has(f.first)) out[f.first] = trimmed(data[f.first].asString());
            }
            const std::string comment = trimmed(data["comment"].asString());
            setStatus(comment);
            cb(true, out, comment);
        }
        catch (const std::exception& e)
        {
            setStatus(std::string("Character builder: ") + e.what() + "; try again.");
            cb(false, LLSD(), e.what());
        }
    });
}

LLSD FSRPAssist::saveSheet(const std::string& pid, const LLSD& sheet_in, bool use_in_rp)
{
    LLSD sheet = LLSD::emptyMap();
    for (const auto& f : sheetFields()) sheet[f.first] = trimmed(sheet_in[f.first].asString());
    if (sheet["name"].asString().empty()) throw std::runtime_error("Give the character a name first.");

    LLSD fields;
    if (!pid.empty()) fields["id"] = pid;
    LLSD existing = pid.empty() ? LLSD() : getProfile(pid);
    const bool was_draft = !existing.isMap() || existing["draft"].asBoolean();
    if (use_in_rp || !existing.isMap())
    {
        fields["character_name"] = sheet["name"].asString();
        fields["label"] = sheet["name"].asString()
            + (sheet["setting"].asString().empty() ? std::string() : " (" + sheet["setting"].asString().substr(0, 40) + ")");
    }
    if (use_in_rp)
    {
        fields["aliases"] = sheet["aliases"].asString();
        fields["regions"] = sheet["regions"].asString();
        // everything except the posting style becomes the dossier Claude writes from
        LLSD body = sheet;
        body["style"] = "";
        body["regions"] = "";
        fields["notes"] = formatSheet(body);
        std::string style = sheet["style"].asString();
        if (!sheet["voice"].asString().empty()) style += (style.empty() ? "" : "\n") + std::string("Voice: ") + sheet["voice"].asString();
        fields["style_notes"] = style;
        fields["titler_title"] = sheet["titler_title"].asString().empty() ? sheet["occupation"].asString() : sheet["titler_title"].asString();
    }
    LLSD p = saveProfile(fields);
    p["sheet"] = sheet;
    p["draft"] = use_in_rp ? false : was_draft;
    writeProfile(p);
    refreshProfile();
    syncTitler(true);
    notify(CHANGED_PROFILES | CHANGED_SCENE);
    return p;
}

std::string FSRPAssist::exportSheet(const std::string& pid) const
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) throw std::runtime_error("Character not found.");
    const std::string dir = gDirUtilp->add(dataDir(), "characters");
    LLFile::mkdir(dir);
    std::string name = p["character_name"].asString().empty() ? p["label"].asString() : p["character_name"].asString();
    for (char& c : name)
    {
        if (std::string("\\/:*?\"<>|").find(c) != std::string::npos) c = '-';
    }
    const std::string path = gDirUtilp->add(dir, name + ".txt");
    llofstream out(path.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!out.is_open()) throw std::runtime_error("Couldn't write " + path);
    std::string text = formatSheet(sheetFor(pid));
    std::string crlf;
    for (char c : text)
    {
        if (c == '\n') crlf += '\r';
        crlf += c;
    }
    out << crlf;
    return path;
}

void FSRPAssist::setDocUrl(const std::string& pid, const std::string& url)
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) throw std::runtime_error("Character not found.");
    p["doc_url"] = trimmed(url);
    writeProfile(p);
    notify(CHANGED_PROFILES);
}

LLSD FSRPAssist::applicationFor(const std::string& pid) const
{
    LLSD p = getProfile(pid);
    return p.isMap() && p["app"].isMap() ? p["app"] : LLSD::emptyMap();
}

void FSRPAssist::saveApplication(const std::string& pid, const LLSD& app)
{
    LLSD p = getProfile(pid);
    if (!p.isMap()) throw std::runtime_error("Save the character on the Builder tab first.");
    p["app"] = app;
    p["updated"] = nowSecs();
    writeProfile(p);
    notify(CHANGED_PROFILES);
}

std::string FSRPAssist::characterImageDir(const std::string& pid) const
{
    if (!isHexId(pid, 12)) throw std::runtime_error("Character not found.");
    std::string dir = gDirUtilp->add(dataDir(), "characters");
    LLFile::mkdir(dir);
    dir = gDirUtilp->add(dir, pid);
    LLFile::mkdir(dir);
    dir = gDirUtilp->add(dir, "images");
    LLFile::mkdir(dir);
    return dir;
}

// ============================================================================ drafting

void FSRPAssist::draft(const std::string& notes, const std::string& length_in)
{
    if (mBusy)
    {
        setStatus("Already working on a draft.");
        return;
    }
    mLastDraftActivity = nowSecs();
    if (!mProfile.isMap())
    {
        setStatus("No character for this region. Pick one at the top, or add the region on the Characters tab.");
        return;
    }
    LLSD profile = getProfile(mProfile["id"].asString());
    if (!profile.isMap()) profile = mProfile;

    std::string length = length_in;
    if (lengthText(length).empty()) length = profile["default_length"].asString();
    if (lengthText(length).empty()) length = "medium";
    const S32 n = llclamp(profile.has("num_options") ? profile["num_options"].asInteger() : 3, 1, 5);
    std::string chr = profile["character_name"].asString();
    if (chr.empty()) chr = profile["label"].asString();

    const std::string scene = transcript();
    const S32 last_seq = mSeq;
    std::string msg = "Scene so far, oldest first. Lines marked (you) are " + chr + "'s earlier posts.\n\n"
                    + (scene.empty() ? std::string("(no scene lines yet)") : scene) + "\n\n";
    if (!trimmed(notes).empty()) msg += "Player's notes for this post: " + trimmed(notes) + "\n\n";
    msg += llformat("Write %d options for ", n) + chr + "'s next post. Target length: " + lengthText(length)
         + ". Make the options differ in approach, not just wording.";

    LLSD messages = LLSD::emptyArray();
    messages.append(LLSD().with("role", "user").with("content", msg));

    mBusy = true;
    setStatus("Drafting...");
    syncTitler(true);
    const std::string label = "Draft (" + length + ")" + (trimmed(notes).empty() ? "" : ": " + trimmed(notes));
    callClaude(dossierSystem(profile), messages, gSavedSettings.getS32("RPAssistMaxTokens"),
        [this, messages, label, last_seq](bool ok, const std::string& reply)
    {
        mBusy = false;
        if (ok)
        {
            mThread = messages;
            mThread.append(LLSD().with("role", "assistant").with("content", reply));
            mDisplay.clear();
            DisplayItem u;
            u.user = true;
            u.text = label;
            mDisplay.push_back(u);
            DisplayItem a;
            a.options = parseOptions(reply);
            mDisplay.push_back(a);
            mDraftSeq = last_seq;
            mStatus.clear();
            if (!LLFloaterReg::instanceVisible("fs_rpassist"))
            {
                LLNotificationsUtil::add("SystemMessageTip", LLSD().with("MESSAGE",
                    llformat("RP Assist: %d draft option(s) ready. Open RP Assist to see them.", (S32)a.options.size())));
            }
        }
        else
        {
            mStatus = "Draft failed: " + reply;
            if (!LLFloaterReg::instanceVisible("fs_rpassist")) FSCommon::report_to_nearby_chat("RP Assist: " + mStatus);
        }
        notify(CHANGED_DRAFT | CHANGED_STATUS);
    });
}

void FSRPAssist::refine(const std::string& message)
{
    const std::string text = trimmed(message);
    if (text.empty()) return;
    if (mBusy)
    {
        setStatus("Already working on a draft.");
        return;
    }
    mLastDraftActivity = nowSecs();
    if (!mThread.isArray() || mThread.size() == 0 || !mProfile.isMap())
    {
        setStatus("Make a draft first.");
        return;
    }
    LLSD profile = getProfile(mProfile["id"].asString());
    if (!profile.isMap()) profile = mProfile;

    const std::string new_lines = transcript(mDraftSeq);
    const S32 last_seq = mSeq;
    std::string content = text;
    if (!new_lines.empty()) content = "New scene lines since your last draft:\n" + new_lines + "\n\nPlayer: " + text;
    LLSD messages = mThread;
    messages.append(LLSD().with("role", "user").with("content", content));

    mBusy = true;
    setStatus("Refining...");
    callClaude(dossierSystem(profile), messages, gSavedSettings.getS32("RPAssistMaxTokens"),
        [this, messages, text, last_seq](bool ok, const std::string& reply)
    {
        mBusy = false;
        if (ok)
        {
            mThread = messages;
            mThread.append(LLSD().with("role", "assistant").with("content", reply));
            DisplayItem u;
            u.user = true;
            u.text = text;
            mDisplay.push_back(u);
            DisplayItem a;
            a.options = parseOptions(reply);
            mDisplay.push_back(a);
            mDraftSeq = last_seq;
            mStatus.clear();
        }
        else
        {
            mStatus = "Refine failed: " + reply;
        }
        notify(CHANGED_DRAFT | CHANGED_STATUS);
    });
}

void FSRPAssist::clearDrafts()
{
    mThread = LLSD::emptyArray();
    mDisplay.clear();
    notify(CHANGED_DRAFT);
}

void FSRPAssist::sendInWorld(const std::string& text_in, const std::string& mode_in)
{
    if (!mProfile.isMap())
    {
        setStatus("No character selected, so there's no name to post under.");
        return;
    }
    std::string name = mProfile["character_name"].asString();
    if (name.empty()) name = mProfile["label"].asString();

    // one paragraph: SL chat has no line breaks
    std::string text;
    bool space = false;
    for (char c : trimmed(text_in))
    {
        if (c == '\n' || c == '\r')
        {
            space = true;
            continue;
        }
        if (space)
        {
            LLStringUtil::trimTail(text);
            text += ' ';
            space = false;
            if (c == ' ') continue;
        }
        text += c;
    }
    if (text.empty())
    {
        setStatus("Nothing to send.");
        return;
    }

    const bool starts_name = !name.empty() && startsWith(text, name);
    std::string mode = mode_in;
    if (mode != "emote" && mode != "say")
    {
        const bool lower_start = std::islower((unsigned char)text[0]) || text[0] == '\'';
        mode = (starts_name || lower_start) ? "emote" : "say";
    }
    std::vector<std::string> lines;
    if (mode == "emote")
    {
        std::string body = starts_name ? text.substr(name.size()) : text;
        if (starts_name) LLStringUtil::trimHead(body);
        std::string first = "/me" + std::string(startsWith(body, "'") ? "" : " ") + body;
        std::vector<std::string> pieces = splitBytes(first, SAY_LIMIT - 10);
        for (size_t i = 0; i < pieces.size(); ++i) lines.push_back(i == 0 ? pieces[i] : "/me ..." + pieces[i]);
    }
    else
    {
        lines = splitBytes(text, SAY_LIMIT);
    }
    numberParts(lines);

    const bool via_titler = gSavedSettings.getString("RPAssistPostVia") != "avatar";
    if (via_titler) linkSay("RPAN|" + LLURI::escape(name));
    for (const std::string& line : lines)
    {
        if (via_titler)
        {
            linkSay("RPAS|" + line);
            mPendingSends.push_back({ line, nowSecs() });
        }
        else
        {
            sayOnChannel(line, 0);
        }
    }
    setStatus(llformat("Sent %d line(s) as ", (S32)lines.size()) + (via_titler ? name : std::string("yourself")) + ".");
}

// ============================================================================ continuity check

void FSRPAssist::checkContinuity(const std::string& post_in, result_cb_t cb)
{
    const std::string post = trimmed(post_in);
    if (post.empty())
    {
        cb(false, "Nothing to check: write or pick a post first.");
        return;
    }
    if (mCheckBusy)
    {
        cb(false, "Already checking a post.");
        return;
    }
    if (!mProfile.isMap())
    {
        cb(false, "No character for this region, so there's nothing to check the post against.");
        return;
    }
    LLSD profile = getProfile(mProfile["id"].asString());
    if (!profile.isMap()) profile = mProfile;
    std::string chr = profile["character_name"].asString();
    if (chr.empty()) chr = profile["label"].asString();

    LLSD system = dossierSystem(profile);
    system[0]["text"] = CONTINUITY_INSTRUCTIONS;
    const LLSD sheet = sheetFor(profile["id"].asString());
    if (sheet.isMap() && sheet.size() > 0)
    {
        system[1]["text"] = system[1]["text"].asString() + "\n\nCHARACTER SHEET\n" + formatSheet(sheet);
    }

    const std::string scene = transcript();
    const std::string msg = "Recent scene, oldest first. Lines marked (you) are " + chr + "'s earlier posts.\n\n"
                          + (scene.empty() ? std::string("(no scene lines yet)") : scene)
                          + "\n\nPost to check, written as " + chr + ":\n\n" + post;
    LLSD messages = LLSD::emptyArray();
    messages.append(LLSD().with("role", "user").with("content", msg));

    mCheckBusy = true;
    setStatus("Checking the post for continuity...");
    callClaude(system, messages, 800, [this, cb](bool ok, const std::string& reply)
    {
        mCheckBusy = false;
        mStatus.clear();
        notify(CHANGED_STATUS);
        cb(ok, ok ? trimmed(reply) : "Check failed: " + reply);
    });
}

// ============================================================================ test mode

void FSRPAssist::setTestMode(bool on)
{
    mTestMode = on;
    notify(CHANGED_STATUS | CHANGED_SCENE);
    if (on && mEntries.empty() && hasApiKey() && mProfile.isMap())
    {
        // empty scene: have the partners open it
        runPartnerReply(mTestPartners, "", "", 1, true, gSavedSettings.getBOOL("RPAssistTestShowInChat"));
    }
}

void FSRPAssist::testAddLine(const std::string& speaker_in, const std::string& text_in, bool me, bool emote)
{
    std::string text = trimmed(text_in);
    if (text.empty())
    {
        setStatus("Nothing to post.");
        return;
    }
    std::string speaker = trimmed(speaker_in);
    if (me)
    {
        speaker = mProfile.isMap() ? mProfile["character_name"].asString() : "";
        if (speaker.empty()) speaker = "You";
    }
    if (speaker.empty()) speaker = "Stranger";
    if (emote && !startsWith(text, "/me")) text = "/me" + std::string(startsWith(text, "'") ? "" : " ") + text;
    addEntry(speaker, text, nowSecs(), me, false);
}

void FSRPAssist::partnerReply(const std::string& partners, const std::string& direction,
                              const std::string& length, S32 count, bool opener)
{
    if (mBusy || mNpcRunning)
    {
        setStatus("Already working.");
        return;
    }
    if (!mProfile.isMap())
    {
        setStatus("Pick a character at the top first.");
        return;
    }
    if (!trimmed(partners).empty()) mTestPartners = partners;
    runPartnerReply(trimmed(partners).empty() ? mTestPartners : partners, direction, length, llclamp(count, 1, 4), opener, false);
}

void FSRPAssist::runPartnerReply(const std::string& partners_csv, const std::string& direction,
                                 const std::string& length_in, S32 count, bool opener, bool show_in_chat)
{
    if (!mProfile.isMap()) return;
    LLSD profile = getProfile(mProfile["id"].asString());
    if (!profile.isMap()) profile = mProfile;
    std::string length = lengthText(length_in).empty() ? profile["default_length"].asString() : length_in;
    if (lengthText(length).empty()) length = "medium";

    std::vector<std::string> partners = splitList(partners_csv, 6);
    const std::string scene = transcript();
    std::string msg = "Scene so far, oldest first. Lines marked (you) are the player's character.\n\n"
                    + (scene.empty() ? std::string("(the scene has not started yet; open it)") : scene) + "\n\n";
    if (!partners.empty()) msg += "Scene partners to play: " + join(partners, ", ") + "\n";
    std::string dir = trimmed(direction);
    if (opener && dir.empty()) dir = "Open the scene: set it up and give the player's character something to respond to.";
    if (!dir.empty()) msg += "Direction from the player for this turn: " + dir + "\n";
    msg += llformat("Write the next %d post(s) from the scene partners. Length of each post: ", count) + lengthText(length) + ".";

    LLSD messages = LLSD::emptyArray();
    messages.append(LLSD().with("role", "user").with("content", msg));
    mNpcRunning = true;
    mNpcAgain = false;
    setStatus("Scene partners are writing...");
    callClaude(npcSystem(profile), messages, 1500, [this, show_in_chat](bool ok, const std::string& reply)
    {
        mNpcRunning = false;
        if (!ok)
        {
            setStatus("Scene partner failed: " + reply);
            return;
        }
        S32 added = 0;
        try
        {
            LLSD data = jsonObjectIn(reply);
            for (const auto& post : llsd::inArray(data["posts"]))
            {
                if (added >= 4) break;
                std::string speaker = trimmed(post["speaker"].asString()).substr(0, 64);
                std::string body = trimmed(post["text"].asString());
                if (speaker.empty() || body.empty()) continue;
                const bool emote = post["emote"].asBoolean();
                testAddLine(speaker, body, false, emote);
                if (show_in_chat) FSCommon::report_to_nearby_chat("[RP test] " + sayText(speaker, body, emote));
                ++added;
            }
        }
        catch (const std::exception& e)
        {
            setStatus(std::string("Scene partner ") + e.what() + "; try again.");
            return;
        }
        setStatus(added ? std::string() : std::string("Scene partner returned no posts; try again."));
        if (mNpcAgain && mTestMode)
        {
            mNpcAgain = false;
            runPartnerReply(mTestPartners, "", "", 1, false, show_in_chat);
        }
    });
}

// ============================================================================ highlights

bool FSRPAssist::watched(const std::string& speaker) const
{
    const std::string s = lower(speaker);
    for (const auto& w : mWatch)
    {
        if (s.find(lower(w)) != std::string::npos) return true;
    }
    return false;
}

void FSRPAssist::maybeWatch(const Entry& e)
{
    if (mSuppress || e.me || e.ooc || mWatch.empty() || !watched(e.speaker)) return;
    Pending& p = mHlPending[e.speaker];
    p.seqs.push_back(e.seq);
    p.due = nowSecs() + 4.0;    // wait for the rest of a post SL split into several lines
}

void FSRPAssist::setWatchList(const std::string& names)
{
    mWatch.clear();
    for (const std::string& n : splitList(names, 12)) mWatch.push_back(n.substr(0, 64));
    saveState();
    notify(CHANGED_HIGHLIGHTS);
}

void FSRPAssist::clearHighlights()
{
    mHighlights.clear();
    notify(CHANGED_HIGHLIGHTS);
}

void FSRPAssist::recap(const std::string& name_in)
{
    const std::string name = lower(trimmed(name_in));
    if (name.empty())
    {
        setStatus("Pick someone to recap.");
        return;
    }
    std::vector<Entry> entries;
    for (const Entry* e : windowEntries())
    {
        if (!e->me && !e->ooc && lower(e->speaker).find(name) != std::string::npos) entries.push_back(*e);
    }
    if (entries.size() > 12) entries.erase(entries.begin(), entries.end() - 12);
    if (entries.empty())
    {
        setStatus("No in-character posts from " + trimmed(name_in) + " in the current scene.");
        return;
    }
    startHighlight(entries.back().speaker, entries, true);
}

void FSRPAssist::startHighlight(const std::string& speaker, const std::vector<Entry>& entries, bool recap)
{
    auto push = [this, speaker, entries, recap](const std::vector<std::string>& bullets, bool for_you)
    {
        Highlight h;
        h.id = ++mHlSeq;
        h.speaker = speaker;
        h.time = hhmm(entries.back().ts);
        h.bullets = bullets;
        h.for_you = for_you;
        h.recap = recap;
        mHighlights.push_back(h);
        while (mHighlights.size() > MAX_HIGHLIGHTS) mHighlights.pop_front();
        mHlBusy = false;
        notify(CHANGED_HIGHLIGHTS);
    };

    size_t total = 0;
    for (const Entry& e : entries) total += e.text.size();
    if (!recap && total < 160)
    {
        // short enough to show as it is
        std::vector<std::string> parts;
        for (const Entry& e : entries)
        {
            parts.push_back(e.emote ? speaker + (startsWith(e.text, "'") ? "" : " ") + e.text : e.text);
        }
        const std::string text = join(parts, " ");
        push({ text }, mAliasRe && std::regex_search(text, *mAliasRe));
        return;
    }

    std::string chr = mProfile.isMap() ? mProfile["character_name"].asString() : "";
    if (chr.empty()) chr = "the player's character";
    std::vector<std::string> aliases = mProfile.isMap() ? fromArray(mProfile["aliases"]) : std::vector<std::string>();
    const std::string who = chr + (aliases.empty() ? "" : " (also called " + join(aliases, ", ") + ")");
    std::vector<std::string> context;
    for (const Entry* e : windowEntries())
    {
        if (!e->ooc && e->seq < entries.front().seq) context.push_back(formatEntry(*e));
    }
    if (context.size() > 10) context.erase(context.begin(), context.end() - 10);
    std::vector<std::string> body;
    for (const Entry& e : entries) body.push_back(formatEntry(e));

    const std::string msg = "The player's character: " + who + "\n\n"
                          + "Recent scene for context (oldest first):\n" + (context.empty() ? std::string("(none)") : join(context, "\n")) + "\n\n"
                          + (recap ? "Summarise everything this character has done in the scene so far:\n" : "Summarise this post:\n")
                          + join(body, "\n");
    LLSD messages = LLSD::emptyArray();
    messages.append(LLSD().with("role", "user").with("content", msg));
    mHlBusy = true;
    notify(CHANGED_HIGHLIGHTS);
    callClaude(LLSD(HL_INSTRUCTIONS), messages, 400, [push](bool ok, const std::string& reply)
    {
        if (!ok)
        {
            push({ "(couldn't summarise this post: " + reply + ")" }, false);
            return;
        }
        try
        {
            LLSD data = jsonObjectIn(reply);
            std::vector<std::string> bullets;
            for (const auto& b : llsd::inArray(data["bullets"]))
            {
                std::string t = trimmed(b.asString());
                if (!t.empty() && bullets.size() < 5) bullets.push_back(t);
            }
            if (bullets.empty()) bullets.push_back("(empty summary)");
            push(bullets, data["for_you"].asBoolean());
        }
        catch (const std::exception& e)
        {
            push({ std::string("(couldn't summarise this post: ") + e.what() + ")" }, false);
        }
    });
}

// ============================================================================ in-world

void FSRPAssist::sayOnChannel(const std::string& text, S32 channel) const
{
    const LLWString w = utf8str_to_wstring(text);
    const bool animate = channel == 0 && gSavedSettings.getBOOL("PlayChatAnim");
    FSNearbyChat::sendChatFromViewer(w, w, CHAT_TYPE_NORMAL, animate, channel);
}

void FSRPAssist::linkSay(const std::string& text) const
{
    const S32 channel = linkChannel();
    if (channel > 0) sayOnChannel(text, channel);
}

bool FSRPAssist::drafting() const
{
    return mLastDraftActivity > mLastMyPost && nowSecs() - mLastDraftActivity < 300.0;
}

void FSRPAssist::syncTitler(bool force)
{
    if (!gSavedSettings.getBOOL("RPAssistTitlerSync") || !mRpActive || !mProfile.isMap() || gAgentID.isNull()) return;
    const std::string sync = "RPA1|" + LLURI::escape(mProfile["character_name"].asString())
                           + "|" + LLURI::escape(mProfile["titler_title"].asString())
                           + "|" + LLURI::escape(mProfile["titler_lines"].asString())
                           + "|" + (drafting() ? "1" : "0");
    const F64 now = nowSecs();
    if (force || sync != mTitlerSync || now - mTitlerSent > 30.0)
    {
        linkSay(sync);
        mTitlerSync = sync;
        mTitlerSent = now;
    }
}

// ============================================================================ export, colours

void FSRPAssist::exportScene(const std::string& path, bool include_ooc) const
{
    llofstream out(path.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!out.is_open()) throw std::runtime_error("Couldn't write " + path);
    const F64 now = nowSecs();
    std::string chr = mProfile.isMap() ? mProfile["character_name"].asString() : "";
    out << "RP scene, " << (mRegion.empty() ? std::string("unknown region") : mRegion) << ", "
        << formatLocal(now, "%Y-%m-%d %H:%M") << "\r\n";
    if (!chr.empty()) out << "Character: " << chr << "\r\n";
    out << "\r\n";
    S32 lines = 0;
    for (const Entry* e : windowEntries())
    {
        if (e->ooc && !include_ooc) continue;
        Entry copy = *e;
        copy.me = false;    // a log reads better with plain names
        out << formatEntry(copy) << (e->ooc ? "   (OOC)" : "") << "\r\n";
        ++lines;
    }
    if (!lines) out << "(no posts in the current scene)\r\n";
}

// static
LLColor4 FSRPAssist::speakerColor(const std::string& name)
{
    // Twelve clearly different colours, readable on the dark log. Blue is left out: it's your own colour.
    static const LLColor4 palette[] = {
        LLColor4(0.98f, 0.80f, 0.30f, 1.f),   // gold
        LLColor4(0.45f, 0.90f, 0.45f, 1.f),   // green
        LLColor4(0.98f, 0.50f, 0.78f, 1.f),   // pink
        LLColor4(0.30f, 0.88f, 0.85f, 1.f),   // teal
        LLColor4(1.00f, 0.55f, 0.25f, 1.f),   // orange
        LLColor4(0.78f, 0.58f, 1.00f, 1.f),   // violet
        LLColor4(1.00f, 0.42f, 0.42f, 1.f),   // red
        LLColor4(0.78f, 0.95f, 0.30f, 1.f),   // lime
        LLColor4(0.88f, 0.70f, 0.52f, 1.f),   // sand
        LLColor4(0.95f, 0.40f, 0.95f, 1.f),   // magenta
        LLColor4(0.55f, 0.95f, 0.75f, 1.f),   // mint
        LLColor4(0.95f, 0.95f, 0.60f, 1.f),   // pale yellow
    };
    static const size_t count = sizeof(palette) / sizeof(palette[0]);
    // Colours go to speakers in the order they first post, so the first twelve people this session all
    // get different colours (a hash of the name put some side by side in the same one).
    static std::map<std::string, size_t> assigned;
    std::string key = name;
    for (char& ch : key) ch = (char)std::tolower((unsigned char)ch);
    auto it = assigned.find(key);
    if (it == assigned.end()) it = assigned.emplace(key, assigned.size() % count).first;
    return palette[it->second];
}

// static
void FSRPAssist::colorizeChat(const LLChat& chat, LLUIColor& color)
{
    static LLCachedControl<bool> enabled(gSavedSettings, "RPAssistEnabled", true);
    static LLCachedControl<bool> nearby(gSavedSettings, "RPAssistColorNearbyChat", true);
    if (!enabled || !nearby || !instanceExists()) return;
    if (!instance().mRpActive || !instance().mProfile.isMap()) return;    // only while RP is on in this region
    if (chat.mChatType != CHAT_TYPE_NORMAL && chat.mChatType != CHAT_TYPE_WHISPER && chat.mChatType != CHAT_TYPE_SHOUT) return;
    if (chat.mFromID == gAgentID || chat.mFromID.isNull()) return;
    if (chat.mSourceType == CHAT_SOURCE_AGENT)
    {
        LLAvatarName av_name;
        color = speakerColor(LLAvatarNameCache::get(chat.mFromID, &av_name) ? av_name.getDisplayName() : chat.mFromName);
    }
    else if (chat.mSourceType == CHAT_SOURCE_OBJECT)
    {
        LLViewerObject* obj = gObjectList.findObject(chat.mFromID);
        if (obj && obj->permYouOwner()) return;   // your titler speaking as your character
        color = speakerColor(chat.mFromName);
    }
}

// ============================================================================ RP chatter

// static
bool FSRPAssist::interceptChatBar(const std::string& text)
{
    return instanceExists() && instance().handleChatBar(text);
}

bool FSRPAssist::handleChatBar(const std::string& text_in)
{
    const std::string text = trimmed(text_in);

    // "/rp test [name]": a throwaway character for this region, for trying RP Assist out
    const std::string lc = lower(text);
    if (lc == "/rp test" || startsWith(lc, "/rp test "))
    {
        LLSD p = createTestCharacter(text.size() > 8 ? text.substr(9) : std::string());
        FSCommon::report_to_nearby_chat(p.isMap()
            ? "RP Assist: test character " + p["character_name"].asString() + " created for " + mRegion
              + ". RP is on here. Try /4 waves. or open RP Assist and click Draft. Delete it on the Characters tab when done."
            : std::string("RP Assist: wait until you've arrived in a region, then try again."));
        return true;
    }

    // "/rp", "/rp on", "/rp off": roleplay on or off in this region
    if (lc == "/rp" || lc == "/rp on" || lc == "/rp off")
    {
        const bool on = lc == "/rp" ? !mRpActive : lc == "/rp on";
        setRpHere(on);
        FSCommon::report_to_nearby_chat(std::string("RP Assist: RP ") + (on ? "on" : "off") + " in " + mRegion
            + (on ? (mProfile.isMap() ? " as " + mProfile["character_name"].asString() : std::string(" (no character picked yet)"))
                  : std::string(". No alerts or scene tracking here.")));
        return true;
    }

    if (lc == "/outfits")
    {
        LLFloaterReg::showInstance("fs_outfits");
        return true;
    }

    // "/look", "/look Battle", "/look +Longsword", "/look off Longsword": the current character's looks
    if (lc == "/look" || startsWith(lc, "/look "))
    {
        const std::string arg = trimmed(text.substr(5));
        if (!mProfile.isMap())
        {
            FSCommon::report_to_nearby_chat("RP Assist: no character for this region, so no looks to choose from.");
            return true;
        }
        FSRPLooks& looks = FSRPLooks::instance();
        if (arg.empty())
        {
            bool loading = false;
            std::vector<std::string> full, extra;
            for (const FSRPLooks::Look& l : looks.looksFor(mProfile, false, loading))
            {
                (l.addon ? extra : full).push_back(l.addon ? "+" + l.label : l.label);
            }
            const std::string tag = FSRPLooks::tagOf(mProfile);
            std::string msg = "RP Assist: looks for " + FSRPLooks::nameOf(mProfile) + (tag.empty() ? "" : " [" + tag + "]") + ": ";
            msg += full.empty() ? std::string("none") : join(full, ", ");
            if (!extra.empty()) msg += ". Add-ons: " + join(extra, ", ");
            msg += full.empty() && extra.empty()
                ? ". Name outfits \"[" + (tag.empty() ? std::string("Tag") : tag) + "] " + FSRPLooks::nameOf(mProfile) + " - Look\" in My Outfits."
                : ". Type /look <name>, or /look off <add-on>.";
            if (loading) msg += " (Outfits are still loading.)";
            FSCommon::report_to_nearby_chat(msg);
            return true;
        }
        const bool off = startsWith(lower(arg), "off ");
        FSRPLooks::Look look;
        if (!looks.findLook(mProfile, off ? trimmed(arg.substr(4)) : arg, look))
        {
            FSCommon::report_to_nearby_chat("RP Assist: no look called \"" + arg + "\" for this character. Type /look to see the list.");
            return true;
        }
        if (off) looks.takeOff(look);
        else wearLook(look.id.asString(), false);
        if (!looks.status().empty()) FSCommon::report_to_nearby_chat("RP Assist: " + looks.status());
        return true;
    }

    if (!gSavedSettings.getBOOL("RPAssistChatterEnabled")) return false;

    // "/draft notes": draft options without opening the window
    if (lower(text) == "/draft" || startsWith(lower(text), "/draft "))
    {
        const std::string notes = trimmed(text.substr(6));
        if (!hasApiKey())
        {
            FSCommon::report_to_nearby_chat("RP Assist: set up AI help on the RP Assist Settings tab first (it's optional).");
        }
        else if (!mProfile.isMap())
        {
            FSCommon::report_to_nearby_chat("RP Assist: no character for this region. Pick one in the RP Assist window.");
        }
        else
        {
            draft(notes, "");
            FSCommon::report_to_nearby_chat("RP Assist: drafting options" + (notes.empty() ? std::string() : " (" + notes + ")") + "...");
        }
        return true;
    }
    // "/ooc text": out of character, wrapped in your OOC brackets
    if (startsWith(lower(text), "/ooc "))
    {
        const std::string body = trimmed(text.substr(5));
        if (!body.empty())
        {
            std::string pre = gSavedSettings.getString("FSOOCPrefix");
            std::string post = gSavedSettings.getString("FSOOCPostfix");
            if (pre.empty()) pre = "((";
            if (post.empty()) post = "))";
            sayOnChannel(pre + " " + body + " " + post, 0);
        }
        return true;
    }

    // "/<n> body" (needs RP titler v2)
    if (gSavedSettings.getString("RPAssistPostVia") == "avatar") return false;
    if (text.size() < 2 || text[0] != '/' || !std::isdigit((unsigned char)text[1])) return false;
    size_t d = 1;
    while (d < text.size() && std::isdigit((unsigned char)text[d])) ++d;
    if (d < text.size() && text[d] != ' ') return false;
    S32 channel = 0;
    try { channel = std::stoi(text.substr(1, d - 1)); } catch (...) { return false; }
    const std::string body = trimmed(text.substr(d));

    const S32 emote_ch = gSavedSettings.getS32("RPAssistEmoteChannel");
    const S32 scene_ch = gSavedSettings.getS32("RPAssistNarrateChannel");
    const S32 npc_ch   = gSavedSettings.getS32("RPAssistNpcChannel");

    if (channel == emote_ch && emote_ch > 0)
    {
        std::string name = mProfile.isMap() ? mProfile["character_name"].asString() : "";
        if (name.empty()) return false;          // no RP Assist character: let the titler's own /4 handle it
        if (body.empty()) return true;
        std::string b = body;
        if (startsWith(b, name + " ") || startsWith(b, name + "'")) b = trimmed(b.substr(name.size()));
        speakAs(name, b, true);
        return true;
    }
    if (channel == scene_ch && scene_ch > 0)
    {
        if (body.empty()) return true;
        std::string b = body;
        if (startsWith(b, "/me")) b = trimmed(b.substr(3));
        speakAs(" ", b, false);                  // a blank name shows the text on its own
        return true;
    }
    if (channel == npc_ch && npc_ch > 0)
    {
        if (body.empty()) return true;
        // "Ser Bran: draws his sword."  or just text, which reuses the last name
        std::string name;
        std::string b = body;
        const size_t colon = body.find(':');
        if (colon != std::string::npos && colon > 0 && colon <= 40)
        {
            name = trimmed(body.substr(0, colon));
            b = trimmed(body.substr(colon + 1));
        }
        if (name.empty()) name = mLastNpc;
        if (name.empty())
        {
            FSCommon::report_to_nearby_chat(llformat("RP Assist: say who's speaking first, e.g. /%d Ser Bran: draws his sword.", npc_ch));
            return true;
        }
        if (b.empty()) return true;
        mLastNpc = name;
        speakAs(name, b, true);
        return true;
    }
    return false;
}

// Said by the titler under `name`: an emote, or plain speech when allow_say and the text opens with a quote.
void FSRPAssist::speakAs(const std::string& name, const std::string& body_in, bool allow_say)
{
    std::string body = body_in;
    if (startsWith(body, "/me")) body = body.substr(3);
    std::string first;
    const bool quoted = startsWith(trimmed(body), "\"") || startsWith(trimmed(body), "\xE2\x80\x9C");
    std::vector<std::string> lines;
    if (allow_say && quoted)
    {
        lines = splitBytes(trimmed(body), SAY_LIMIT);
    }
    else
    {
        const bool glue = startsWith(body, "'") || startsWith(body, ",");
        if (!glue) LLStringUtil::trimHead(body);
        first = "/me" + std::string(glue ? "" : " ") + body;
        std::vector<std::string> pieces = splitBytes(first, SAY_LIMIT - 10);
        for (size_t i = 0; i < pieces.size(); ++i) lines.push_back(i == 0 ? pieces[i] : "/me ..." + pieces[i]);
    }
    numberParts(lines);
    linkSay("RPAN|" + LLURI::escape(name));
    for (const std::string& line : lines)
    {
        linkSay("RPAS|" + line);
        mPendingSends.push_back({ line, nowSecs() });
    }
}

// ============================================================================ tick (1 Hz)

void FSRPAssist::onTick()
{
    if (!mInitialized || LLApp::isExiting()) return;
    const F64 now = nowSecs();

    if (now - mLastRegionCheck > 2.0)
    {
        mLastRegionCheck = now;
        if (LLViewerRegion* region = gAgent.getRegion()) setRegion(region->getName());
    }

    // highlights: one summary at a time, once a speaker's post has finished arriving
    if (!mHlBusy && !mHlPending.empty())
    {
        for (auto it = mHlPending.begin(); it != mHlPending.end(); ++it)
        {
            if (it->second.due > now) continue;
            const std::string speaker = it->first;
            std::set<S32> seqs(it->second.seqs.begin(), it->second.seqs.end());
            mHlPending.erase(it);
            std::vector<Entry> entries;
            for (const Entry& e : mEntries)
            {
                if (seqs.count(e.seq)) entries.push_back(e);
            }
            if (!entries.empty()) startHighlight(speaker, entries, false);
            break;
        }
    }

    // posts sent through the titler that never came back
    if (!mPendingSends.empty() && now - mPendingSends.front().sent > 15.0)
    {
        mPendingSends.clear();
        setStatus("The titler didn't repeat your post. Is RP titler v2 worn? (Settings: Post via)");
    }

    syncTitler(false);
    FSRPLooks::instance().onTick();

    // roster: who's typing, and how long since each post
    if (mRpActive && LLFloaterReg::instanceVisible("fs_rpassist"))
    {
        std::set<LLUUID> typing;
        for (const RosterRow& r : roster())
        {
            if (r.typing) typing.insert(r.agent);
        }
        if (typing != mTypingNow || now - mLastRosterTick > 15.0)
        {
            mTypingNow.swap(typing);
            mLastRosterTick = now;
            notify(CHANGED_ROSTER);
        }
    }

    // the real typing indicator while you're drafting
    if (gSavedSettings.getBOOL("RPAssistTypingIndicator"))
    {
        const bool d = drafting();
        if (d && (!mTyping || now - mTypingSent > 4.0))
        {
            gAgent.startTyping();
            mTyping = true;
            mTypingSent = now;
        }
        else if (!d && mTyping)
        {
            gAgent.stopTyping();
            mTyping = false;
        }
    }
}
