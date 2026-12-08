/**
 * @file fsrpapplication.cpp
 * @brief Meltonian Viewer: character applications for RP sims.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Meltonian Viewer additions.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fsrpapplication.h"

#include "fsrpassist.h"
#include "lldir.h"
#include "lldiriterator.h"
#include "llfile.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <sstream>
#include <stdexcept>

namespace
{
    const char* GENERIC_TEMPLATE =
        "# Meltonian Viewer character application template.\n"
        "# Copy this file, name it after your sim (for example Folklorica.txt) and change the\n"
        "# questions to match the sim's own application form. Lines starting with # are notes.\n"
        "#\n"
        "# name:   the sim or form name, shown in the viewer and at the top of the Word file\n"
        "# apply:  where applications go (a web form, a Discord invite...)\n"
        "# rules:  the sim's rules page\n"
        "# images: how many pictures the application needs (0 = none)\n"
        "# field:  key | question as the sim words it | required or optional | min words | max words | hint\n"
        "#\n"
        "# Keys that match the Builder (name, aliases, setting, species, age, gender, occupation,\n"
        "# titler_title, appearance, personality, voice, background, goals, relationships, skills,\n"
        "# flaws, style) use the Builder's text. Any other key is an extra answer you fill in on the\n"
        "# Application tab. 0 words means no limit.\n"
        "\n"
        "name: Generic RP sim\n"
        "apply:\n"
        "rules:\n"
        "images: 1\n"
        "\n"
        "field: ooc_name | Your Second Life username | required | 0 | 0 | Your account name, not your display name\n"
        "field: name | Character name | required | 0 | 0 | The name your titler will show\n"
        "field: aliases | Nicknames or titles | optional | 0 | 0 |\n"
        "field: species | Species or race | required | 0 | 0 | Use the sim's own list if it has one\n"
        "field: age | Age | required | 0 | 0 |\n"
        "field: gender | Gender | optional | 0 | 0 |\n"
        "field: occupation | Occupation or role | required | 0 | 0 |\n"
        "field: appearance | Appearance | required | 40 | 0 | What other characters see\n"
        "field: personality | Personality | required | 40 | 0 |\n"
        "field: background | Background | required | 150 | 1000 | Where they come from and how they came to the sim\n"
        "field: goals | Goals and motivations | required | 20 | 0 |\n"
        "field: relationships | Relationships | optional | 0 | 0 | Ask before naming another player's character\n"
        "field: skills | Skills and abilities | required | 0 | 0 | Keep powers inside the sim's limits\n"
        "field: flaws | Flaws and weaknesses | required | 0 | 0 | Admins look for these\n"
        "field: rp_experience | Your roleplay experience | optional | 0 | 0 | Other sims, and how long you have roleplayed\n"
        "field: rules_read | Have you read the sim rules? | required | 0 | 0 | Some sims hide a password in the rules for this answer\n";

    std::string trim(const std::string& s)
    {
        size_t a = 0, b = s.size();
        while (a < b && std::isspace((unsigned char)s[a])) ++a;
        while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
        return s.substr(a, b - a);
    }

    std::string lower(std::string s)
    {
        for (char& c : s) c = (char)std::tolower((unsigned char)c);
        return s;
    }

    std::vector<std::string> splitBar(const std::string& s)
    {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s)
        {
            if (c == '|') { out.push_back(trim(cur)); cur.clear(); }
            else cur += c;
        }
        out.push_back(trim(cur));
        return out;
    }

    bool readFile(const std::string& path, std::string& out)
    {
        llifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in.is_open()) return false;
        std::ostringstream ss;
        ss << in.rdbuf();
        out = ss.str();
        return true;
    }

    bool isSheetKey(const std::string& key)
    {
        for (const auto& f : FSRPAssist::sheetFields())
        {
            if (f.first == key) return true;
        }
        return false;
    }

    FSRPApp::Template parseTemplate(const std::string& text, const std::string& file)
    {
        FSRPApp::Template t;
        t.file = file;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            line = trim(line);
            if (line.empty() || line[0] == '#') continue;
            const size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            const std::string key = lower(trim(line.substr(0, colon)));
            const std::string value = trim(line.substr(colon + 1));
            if (key == "name") t.name = value;
            else if (key == "apply") t.apply_url = value;
            else if (key == "rules") t.rules_url = value;
            else if (key == "images") t.min_images = llmax(0, atoi(value.c_str()));
            else if (key == "field")
            {
                std::vector<std::string> parts = splitBar(value);
                if (parts.empty() || parts[0].empty()) continue;
                FSRPApp::Field f;
                f.key = lower(parts[0]);
                for (char& c : f.key) if (c == ' ') c = '_';
                f.label = parts.size() > 1 && !parts[1].empty() ? parts[1] : parts[0];
                f.required = parts.size() > 2 && lower(parts[2]).rfind("req", 0) == 0;
                f.min_words = parts.size() > 3 ? llmax(0, atoi(parts[3].c_str())) : 0;
                f.max_words = parts.size() > 4 ? llmax(0, atoi(parts[4].c_str())) : 0;
                for (size_t i = 5; i < parts.size(); ++i)      // a hint may itself contain a bar
                {
                    f.hint += (i > 5 ? " | " : "") + parts[i];
                }
                f.on_sheet = isSheetKey(f.key);
                t.fields.push_back(f);
            }
        }
        if (t.name.empty()) t.name = file.empty() ? std::string("Generic RP sim") : file;
        if (t.fields.empty())       // a template with no questions is no use; fall back to the Builder fields
        {
            for (const auto& sf : FSRPAssist::sheetFields())
            {
                if (sf.first == "regions" || sf.first == "style" || sf.first == "titler_title") continue;
                FSRPApp::Field f;
                f.key = sf.first;
                f.label = sf.second;
                f.on_sheet = true;
                f.required = sf.first == "name";
                t.fields.push_back(f);
            }
        }
        return t;
    }

    // ------------------------------------------------------------------ zip (stored, no compression)

    U32 crc32of(const std::string& data)
    {
        static U32 table[256];
        static bool ready = false;
        if (!ready)
        {
            for (U32 i = 0; i < 256; ++i)
            {
                U32 c = i;
                for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                table[i] = c;
            }
            ready = true;
        }
        U32 crc = 0xFFFFFFFFu;
        for (unsigned char b : data) crc = table[(crc ^ b) & 0xFF] ^ (crc >> 8);
        return crc ^ 0xFFFFFFFFu;
    }

    void put16(std::string& s, U32 v) { s += (char)(v & 0xFF); s += (char)((v >> 8) & 0xFF); }
    void put32(std::string& s, U32 v) { put16(s, v & 0xFFFF); put16(s, (v >> 16) & 0xFFFF); }

    struct ZipFile
    {
        struct Entry { std::string name; U32 crc; U32 size; U32 offset; };
        std::string        out;
        std::vector<Entry> entries;
        U32                dos_time = 0, dos_date = 0;

        ZipFile()
        {
            time_t now = time(nullptr);
            struct tm tmv;
#if LL_WINDOWS
            localtime_s(&tmv, &now);
#else
            localtime_r(&now, &tmv);
#endif
            dos_time = (U32)((tmv.tm_hour << 11) | (tmv.tm_min << 5) | (tmv.tm_sec / 2));
            dos_date = (U32)(((tmv.tm_year + 1900 - 1980) << 9) | ((tmv.tm_mon + 1) << 5) | tmv.tm_mday);
        }

        void add(const std::string& name, const std::string& data)
        {
            Entry e{ name, crc32of(data), (U32)data.size(), (U32)out.size() };
            put32(out, 0x04034b50);
            put16(out, 20); put16(out, 0x0800); put16(out, 0);       // version, flags (UTF-8 names), stored
            put16(out, dos_time); put16(out, dos_date);
            put32(out, e.crc); put32(out, e.size); put32(out, e.size);
            put16(out, (U32)name.size()); put16(out, 0);
            out += name;
            out += data;
            entries.push_back(e);
        }

        std::string finish()
        {
            const U32 cd_start = (U32)out.size();
            for (const Entry& e : entries)
            {
                put32(out, 0x02014b50);
                put16(out, 20); put16(out, 20); put16(out, 0x0800); put16(out, 0);
                put16(out, dos_time); put16(out, dos_date);
                put32(out, e.crc); put32(out, e.size); put32(out, e.size);
                put16(out, (U32)e.name.size()); put16(out, 0); put16(out, 0);
                put16(out, 0); put16(out, 0); put32(out, 0);
                put32(out, e.offset);
                out += e.name;
            }
            const U32 cd_size = (U32)out.size() - cd_start;
            put32(out, 0x06054b50);
            put16(out, 0); put16(out, 0);
            put16(out, (U32)entries.size()); put16(out, (U32)entries.size());
            put32(out, cd_size); put32(out, cd_start);
            put16(out, 0);
            return out;
        }
    };

    // ------------------------------------------------------------------ WordprocessingML

    std::string xmlEscape(const std::string& s)
    {
        std::string o;
        o.reserve(s.size());
        for (unsigned char c : s)
        {
            switch (c)
            {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default:
                if (c < 0x20 && c != '\t') break;      // not allowed in XML
                o += (char)c;
            }
        }
        return o;
    }

    std::string run(const std::string& text, bool bold = false, bool italic = false)
    {
        std::string r = "<w:r>";
        if (bold || italic)
        {
            r += "<w:rPr>";
            if (bold) r += "<w:b/>";
            if (italic) r += "<w:i/>";
            r += "</w:rPr>";
        }
        return r + "<w:t xml:space=\"preserve\">" + xmlEscape(text) + "</w:t></w:r>";
    }

    std::string para(const std::string& text, const std::string& style = "", bool italic = false)
    {
        std::string p = "<w:p>";
        if (!style.empty()) p += "<w:pPr><w:pStyle w:val=\"" + style + "\"/></w:pPr>";
        return p + run(text, false, italic) + "</w:p>";
    }

    // Text as paragraphs: blank lines separate paragraphs, single line breaks stay inside one.
    std::string paragraphs(const std::string& text)
    {
        std::string out;
        std::istringstream in(text);
        std::string line, cur;
        std::vector<std::string> lines;
        auto flush = [&]()
        {
            if (lines.empty()) return;
            out += "<w:p>";
            for (size_t i = 0; i < lines.size(); ++i)
            {
                if (i) out += "<w:r><w:br/></w:r>";
                out += run(lines[i]);
            }
            out += "</w:p>";
            lines.clear();
        };
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (trim(line).empty()) flush();
            else lines.push_back(line);
        }
        flush();
        return out;
    }

    std::string picture(int n, const std::string& rid, const std::string& name, S64 cx, S64 cy)
    {
        const std::string id = std::to_string(n);
        const std::string w = std::to_string(cx), h = std::to_string(cy);
        return
            "<w:p><w:pPr><w:jc w:val=\"center\"/><w:keepNext/></w:pPr><w:r><w:drawing>"
            "<wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\">"
            "<wp:extent cx=\"" + w + "\" cy=\"" + h + "\"/>"
            "<wp:docPr id=\"" + id + "\" name=\"Picture " + id + "\"/>"
            "<wp:cNvGraphicFramePr><a:graphicFrameLocks noChangeAspect=\"1\"/></wp:cNvGraphicFramePr>"
            "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
            "<pic:pic><pic:nvPicPr><pic:cNvPr id=\"" + id + "\" name=\"" + xmlEscape(name) + "\"/><pic:cNvPicPr/></pic:nvPicPr>"
            "<pic:blipFill><a:blip r:embed=\"" + rid + "\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill>"
            "<pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"" + w + "\" cy=\"" + h + "\"/></a:xfrm>"
            "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr></pic:pic>"
            "</a:graphicData></a:graphic></wp:inline></w:drawing></w:r></w:p>";
    }

    const char* STYLES_XML =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
        "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Calibri\" w:hAnsi=\"Calibri\" w:eastAsia=\"Calibri\" w:cs=\"Calibri\"/>"
        "<w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/><w:lang w:val=\"en-US\"/></w:rPr></w:rPrDefault>"
        "<w:pPrDefault><w:pPr><w:spacing w:after=\"120\" w:line=\"276\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>"
        "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:qFormat/></w:style>"
        "<w:style w:type=\"paragraph\" w:styleId=\"Title\"><w:name w:val=\"Title\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/>"
        "<w:pPr><w:jc w:val=\"center\"/><w:spacing w:after=\"60\"/></w:pPr><w:rPr><w:rFonts w:ascii=\"Cambria\" w:hAnsi=\"Cambria\"/><w:b/><w:color w:val=\"1F3A5F\"/><w:sz w:val=\"48\"/><w:szCs w:val=\"48\"/></w:rPr></w:style>"
        "<w:style w:type=\"paragraph\" w:styleId=\"Subtitle\"><w:name w:val=\"Subtitle\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/>"
        "<w:pPr><w:jc w:val=\"center\"/><w:spacing w:after=\"240\"/></w:pPr><w:rPr><w:i/><w:color w:val=\"555555\"/></w:rPr></w:style>"
        "<w:style w:type=\"paragraph\" w:styleId=\"Heading1\"><w:name w:val=\"heading 1\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/>"
        "<w:pPr><w:keepNext/><w:spacing w:before=\"300\" w:after=\"80\"/><w:pBdr><w:bottom w:val=\"single\" w:sz=\"4\" w:space=\"1\" w:color=\"9DB4CF\"/></w:pBdr><w:outlineLvl w:val=\"0\"/></w:pPr>"
        "<w:rPr><w:rFonts w:ascii=\"Cambria\" w:hAnsi=\"Cambria\"/><w:b/><w:color w:val=\"1F3A5F\"/><w:sz w:val=\"28\"/><w:szCs w:val=\"28\"/></w:rPr></w:style>"
        "<w:style w:type=\"paragraph\" w:styleId=\"Caption\"><w:name w:val=\"caption\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/>"
        "<w:pPr><w:jc w:val=\"center\"/><w:spacing w:after=\"240\"/></w:pPr><w:rPr><w:i/><w:color w:val=\"555555\"/><w:sz w:val=\"20\"/><w:szCs w:val=\"20\"/></w:rPr></w:style>"
        "</w:styles>";

    std::string imageExt(const std::string& path)
    {
        std::string ext = lower(gDirUtilp->getExtension(path));
        return ext == "jpeg" ? std::string("jpg") : ext;
    }

    // Fit w x h pixels (96 dpi) into a box, never enlarging. EMU = 914400 per inch.
    void fitEmu(S32 w, S32 h, S64 max_cx, S64 max_cy, S64& cx, S64& cy)
    {
        if (w <= 0 || h <= 0) { w = 4; h = 3; }
        cx = (S64)w * 9525;
        cy = (S64)h * 9525;
        if (cx > max_cx) { cy = cy * max_cx / cx; cx = max_cx; }
        if (cy > max_cy) { cx = cx * max_cy / cy; cy = max_cy; }
    }

    std::string statusLine(const LLSD& app)
    {
        std::string s = app["status"].asString().empty() ? std::string("Draft") : app["status"].asString();
        if (!app["submitted_where"].asString().empty()) s += " · " + app["submitted_where"].asString();
        return s;
    }
}

namespace FSRPApp
{

const std::vector<std::string>& statuses()
{
    static const std::vector<std::string> s = { "Draft", "Submitted", "Changes requested", "Approved", "Active" };
    return s;
}

bool statusAllowsPlay(const LLSD& app)
{
    if (!app.isMap()) return true;
    if (app["no_approval"].asBoolean()) return true;
    const std::string s = app["status"].asString();
    return s == "Approved" || s == "Active";
}

std::string templatesDir()
{
    const std::string dir = gDirUtilp->add(FSRPAssist::instance().dataDir(), "templates");
    LLFile::mkdir(dir);
    const std::string generic = gDirUtilp->add(dir, "Generic.txt");
    if (!LLFile::isfile(generic))
    {
        llofstream out(generic.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
        if (out.is_open())
        {
            for (const char* p = GENERIC_TEMPLATE; *p; ++p)
            {
                if (*p == '\n') out << '\r';
                out << *p;
            }
        }
    }
    return dir;
}

std::vector<std::string> listTemplates()
{
    std::vector<std::string> names;
    const std::string dir = templatesDir();
    LLDirIterator it(dir, "*.txt");
    std::string f;
    while (it.next(f))
    {
        names.push_back(f.substr(0, f.size() - 4));
    }
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return names;
}

Template loadTemplate(const std::string& file)
{
    std::string text;
    if (!file.empty() && file.find_first_of("\\/") == std::string::npos
        && readFile(gDirUtilp->add(templatesDir(), file + ".txt"), text))
    {
        return parseTemplate(text, file);
    }
    templatesDir();
    if (readFile(gDirUtilp->add(templatesDir(), "Generic.txt"), text)) return parseTemplate(text, "Generic");
    return parseTemplate(GENERIC_TEMPLATE, "");
}

S32 wordCount(const std::string& text)
{
    S32 n = 0;
    bool in_word = false;
    for (unsigned char c : text)
    {
        const bool space = std::isspace(c) != 0;
        if (!space && !in_word) ++n;
        in_word = !space;
    }
    return n;
}

std::string answerFor(const Field& f, const LLSD& sheet, const LLSD& app)
{
    return trim(f.on_sheet ? sheet[f.key].asString() : app["extra"][f.key].asString());
}

std::vector<Check> checklist(const Template& t, const LLSD& sheet, const LLSD& app, S32& problems)
{
    problems = 0;
    std::vector<Check> out;
    for (const Field& f : t.fields)
    {
        Check c;
        c.key = f.key;
        c.label = f.label;
        const std::string a = answerFor(f, sheet, app);
        c.words = wordCount(a);
        c.ai = app["ai_fields"].has(f.key);
        if (a.empty())
        {
            c.ok = !f.required;
            c.state = f.required ? "Missing" : "Optional, empty";
        }
        else if (f.min_words > 0 && c.words < f.min_words)
        {
            c.ok = false;
            c.state = "Too short (" + std::to_string(c.words) + "/" + std::to_string(f.min_words) + " words)";
        }
        else if (f.max_words > 0 && c.words > f.max_words)
        {
            c.ok = false;
            c.state = "Too long (" + std::to_string(c.words) + "/" + std::to_string(f.max_words) + " words)";
        }
        else
        {
            c.state = "OK (" + std::to_string(c.words) + (c.words == 1 ? " word)" : " words)");
        }
        if (c.ai) c.state += " · AI-drafted";
        if (!c.ok) ++problems;
        out.push_back(c);
    }
    if (t.min_images > 0 || (app["images"].isArray() && app["images"].size() > 0))
    {
        Check c;
        c.key = "_images";
        c.label = "Pictures";
        c.words = app["images"].isArray() ? (S32)app["images"].size() : 0;
        c.ok = c.words >= t.min_images;
        c.state = c.ok ? std::to_string(c.words) + (c.words == 1 ? " picture" : " pictures")
                       : "Needs " + std::to_string(t.min_images) + " (has " + std::to_string(c.words) + ")";
        if (!c.ok) ++problems;
        out.push_back(c);
    }
    return out;
}

std::vector<std::string> discordParts(const Template& t, const LLSD& sheet, const LLSD& app, size_t limit)
{
    // one block per answered question
    std::vector<std::string> blocks;
    blocks.push_back("**Character application: " + sheet["name"].asString() + "**" + (t.name.empty() ? std::string() : " (" + t.name + ")"));
    for (const Field& f : t.fields)
    {
        const std::string a = answerFor(f, sheet, app);
        if (a.empty()) continue;
        blocks.push_back("**" + f.label + "**\n" + a);
    }
    if (app["images"].isArray() && app["images"].size() > 0)
    {
        std::string b = "**Pictures** (attached)";
        S32 i = 0;
        for (const LLSD& img : llsd::inArray(app["images"]))
        {
            ++i;
            const std::string cap = img["caption"].asString();
            b += "\n" + std::to_string(i) + ". " + (cap.empty() ? img["file"].asString() : cap);
        }
        blocks.push_back(b);
    }

    // a block too long for one message is cut at line breaks, then sentence ends, then spaces
    std::vector<std::string> pieces;
    for (const std::string& b : blocks)
    {
        std::string rest = b;
        while (rest.size() > limit)
        {
            size_t cut = rest.rfind('\n', limit);
            if (cut == std::string::npos || cut < limit / 2) cut = rest.rfind(". ", limit);
            if (cut != std::string::npos && cut >= limit / 2 && rest[cut] == '.') ++cut;
            if (cut == std::string::npos || cut < limit / 2) cut = rest.rfind(' ', limit);
            if (cut == std::string::npos || cut == 0) cut = limit;
            // don't split inside a UTF-8 character
            while (cut > 0 && cut < rest.size() && ((unsigned char)rest[cut] & 0xC0) == 0x80) --cut;
            pieces.push_back(trim(rest.substr(0, cut)));
            rest = trim(rest.substr(cut));
        }
        if (!rest.empty()) pieces.push_back(rest);
    }

    std::vector<std::string> parts;
    std::string cur;
    for (const std::string& p : pieces)
    {
        if (!cur.empty() && cur.size() + 2 + p.size() > limit)
        {
            parts.push_back(cur);
            cur.clear();
        }
        cur += (cur.empty() ? "" : "\n\n") + p;
    }
    if (!cur.empty()) parts.push_back(cur);
    if (parts.size() > 1)
    {
        for (size_t i = 0; i < parts.size(); ++i)
        {
            parts[i] = "(" + std::to_string(i + 1) + "/" + std::to_string(parts.size()) + ")\n" + parts[i];
        }
    }
    return parts;
}

std::string plainText(const Template& t, const LLSD& sheet, const LLSD& app)
{
    std::string s = "Character application: " + sheet["name"].asString() + "\n";
    if (!t.name.empty()) s += t.name + "\n";
    s += "\n";
    for (const Field& f : t.fields)
    {
        const std::string a = answerFor(f, sheet, app);
        if (a.empty()) continue;
        s += f.label + "\n" + a + "\n\n";
    }
    std::string crlf;
    for (char c : s)
    {
        if (c == '\n') crlf += '\r';
        crlf += c;
    }
    return crlf;
}

bool isSupportedImage(const std::string& path)
{
    const std::string ext = imageExt(path);
    return ext == "png" || ext == "jpg";
}

bool imageSize(const std::string& path, S32& width, S32& height)
{
    width = height = 0;
    std::string d;
    if (!readFile(path, d) || d.size() < 24) return false;
    const unsigned char* b = (const unsigned char*)d.data();
    if (b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G')
    {
        width = (S32)((b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19]);
        height = (S32)((b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23]);
        return width > 0 && height > 0;
    }
    if (b[0] == 0xFF && b[1] == 0xD8)
    {
        size_t i = 2;
        while (i + 9 < d.size())
        {
            if (b[i] != 0xFF) { ++i; continue; }
            const unsigned char m = b[i + 1];
            if (m == 0xFF) { ++i; continue; }
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
            const size_t len = (size_t)((b[i + 2] << 8) | b[i + 3]);
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)
            {
                height = (S32)((b[i + 5] << 8) | b[i + 6]);
                width = (S32)((b[i + 7] << 8) | b[i + 8]);
                return width > 0 && height > 0;
            }
            if (len < 2) return false;
            i += 2 + len;
        }
    }
    return false;
}

std::string safeFileName(std::string name)
{
    for (char& c : name)
    {
        if (std::string("\\/:*?\"<>|").find(c) != std::string::npos || (unsigned char)c < 0x20) c = '-';
    }
    name = trim(name);
    while (!name.empty() && name.back() == '.') name.pop_back();
    return name.empty() ? std::string("Character") : name;
}

void writeDocx(const std::string& path, const Template& t, const LLSD& sheet, const LLSD& app, const std::string& image_dir)
{
    ZipFile zip;
    std::string rels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rIdStyles\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>";

    // pictures: read them first so a missing file is simply left out
    struct Pic { std::string rid, media, caption; S32 w, h; };
    std::vector<Pic> pics;
    std::vector<std::pair<std::string, std::string>> media;   // zip name, bytes
    if (app["images"].isArray())
    {
        S32 n = 0;
        for (const LLSD& img : llsd::inArray(app["images"]))
        {
            const std::string file = img["file"].asString();
            if (file.empty() || file.find_first_of("\\/") != std::string::npos) continue;
            const std::string src = gDirUtilp->add(image_dir, file);
            std::string bytes;
            if (!isSupportedImage(src) || !readFile(src, bytes) || bytes.empty()) continue;
            ++n;
            Pic p;
            p.rid = "rIdImg" + std::to_string(n);
            p.media = "image" + std::to_string(n) + "." + imageExt(src);
            p.caption = img["caption"].asString();
            imageSize(src, p.w, p.h);
            rels += "<Relationship Id=\"" + p.rid + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"media/" + p.media + "\"/>";
            media.emplace_back("word/media/" + p.media, bytes);
            pics.push_back(p);
        }
    }
    rels += "</Relationships>";

    std::string body;
    body += para(sheet["name"].asString().empty() ? std::string("Character application") : sheet["name"].asString(), "Title");
    std::string sub = "Character application";
    if (!t.name.empty()) sub += " for " + t.name;
    body += para(sub, "Subtitle");

    int doc_id = 0;
    if (!pics.empty())
    {
        S64 cx, cy;
        fitEmu(pics[0].w, pics[0].h, 3200400, 4114800, cx, cy);      // portrait: 3.5 x 4.5 in at most
        body += picture(++doc_id, pics[0].rid, pics[0].media, cx, cy);
        if (!pics[0].caption.empty()) body += para(pics[0].caption, "Caption");
    }

    for (const Field& f : t.fields)
    {
        const std::string a = answerFor(f, sheet, app);
        if (a.empty()) continue;
        body += para(f.label, "Heading1");
        body += paragraphs(a);
    }

    if (pics.size() > 1)
    {
        body += para("Pictures", "Heading1");
        for (size_t i = 1; i < pics.size(); ++i)
        {
            S64 cx, cy;
            fitEmu(pics[i].w, pics[i].h, 5486400, 6400800, cx, cy);   // 6 x 7 in at most
            body += picture(++doc_id, pics[i].rid, pics[i].media, cx, cy);
            body += para(pics[i].caption.empty() ? "Picture " + std::to_string(i + 1) : pics[i].caption, "Caption");
        }
    }

    const std::string document =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\""
        " xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\""
        " xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\""
        " xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\""
        " xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
        "<w:body>" + body +
        "<w:sectPr><w:pgSz w:w=\"12240\" w:h=\"15840\"/>"
        "<w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"1440\" w:header=\"720\" w:footer=\"720\" w:gutter=\"0\"/>"
        "</w:sectPr></w:body></w:document>";

    const std::string content_types =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Default Extension=\"png\" ContentType=\"image/png\"/>"
        "<Default Extension=\"jpg\" ContentType=\"image/jpeg\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
        "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
        "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
        "</Types>";

    const std::string root_rels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
        "</Relationships>";

    const std::string core =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\""
        " xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:dcterms=\"http://purl.org/dc/terms/\""
        " xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">"
        "<dc:title>" + xmlEscape(sheet["name"].asString() + " - character application") + "</dc:title>"
        "<dc:description>" + xmlEscape(statusLine(app)) + "</dc:description>"
        "<cp:keywords>Meltonian Viewer</cp:keywords>"
        "</cp:coreProperties>";

    zip.add("[Content_Types].xml", content_types);
    zip.add("_rels/.rels", root_rels);
    zip.add("docProps/core.xml", core);
    zip.add("word/document.xml", document);
    zip.add("word/styles.xml", STYLES_XML);
    zip.add("word/_rels/document.xml.rels", rels);
    for (const auto& m : media) zip.add(m.first, m.second);
    const std::string bytes = zip.finish();

    llofstream out(path.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!out.is_open()) throw std::runtime_error("Couldn't write " + path + " (is it open in Word?)");
    out.write(bytes.data(), (std::streamsize)bytes.size());
    if (!out.good()) throw std::runtime_error("Couldn't finish writing " + path);
}

} // namespace FSRPApp
