/**
 * @file fsmeltonianfeed.cpp
 * @brief "New from The Meltonian" on the login page: the latest Substack, Medium and Etsy posts.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fsmeltonianfeed.h"

#include "fspanellogin.h"
#include "llapp.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "lldate.h"
#include "lldir.h"
#include "llfile.h"
#include "llsdjson.h"
#include "llviewercontrol.h"

#include <boost/json.hpp>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace
{
    struct Feed { const char* source; const char* url; };
    const Feed FEEDS[] = {
        { "Substack", "https://meltonian.substack.com/feed" },
        { "Medium",   "https://medium.com/feed/@meltonian" },
        { "Etsy",     "https://www.etsy.com/shop/Meltonian/rss" },
    };
    constexpr F64    REFRESH_SECS = 3 * 3600;
    constexpr size_t MAX_ITEMS    = 8;
    constexpr size_t PER_FEED     = 4;

    bool sFetching = false;

    F64 nowSecs() { return LLDate::now().secondsSinceEpoch(); }

    std::string cachePath() { return gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "meltonian_feed.json"); }
    std::string pagePath()  { return gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "meltonian_login.html"); }

    std::string readFile(const std::string& path)
    {
        std::ifstream in(path.c_str(), std::ios::binary);
        if (!in) return std::string();
        std::stringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    bool writeFile(const std::string& path, const std::string& data)
    {
        std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << data;
        return out.good();
    }

    LLSD loadCache()
    {
        const std::string text = readFile(cachePath());
        if (text.empty()) return LLSD();
        try
        {
            return LlsdFromJson(boost::json::parse(text));
        }
        catch (const std::exception&)
        {
            return LLSD();
        }
    }

    // ---- small RSS reader (RSS 2.0: <item><title><link><pubDate>)

    std::string between(const std::string& s, const std::string& open, const std::string& close, size_t from = 0)
    {
        size_t a = s.find(open, from);
        if (a == std::string::npos) return std::string();
        a = s.find('>', a);
        if (a == std::string::npos) return std::string();
        ++a;
        const size_t b = s.find(close, a);
        if (b == std::string::npos) return std::string();
        return s.substr(a, b - a);
    }

    std::string decodeEntities(const std::string& in)
    {
        std::string out;
        out.reserve(in.size());
        for (size_t i = 0; i < in.size(); ++i)
        {
            if (in[i] != '&')
            {
                out += in[i];
                continue;
            }
            const size_t semi = in.find(';', i);
            if (semi == std::string::npos || semi - i > 10)
            {
                out += in[i];
                continue;
            }
            const std::string ent = in.substr(i + 1, semi - i - 1);
            std::string rep;
            if (ent == "amp") rep = "&";
            else if (ent == "lt") rep = "<";
            else if (ent == "gt") rep = ">";
            else if (ent == "quot") rep = "\"";
            else if (ent == "apos") rep = "'";
            else if (!ent.empty() && ent[0] == '#')
            {
                U32 cp = 0;
                try { cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) ? std::stoul(ent.substr(2), nullptr, 16) : std::stoul(ent.substr(1)); }
                catch (...) { cp = 0; }
                if (cp) rep = wstring_to_utf8str(LLWString(1, (llwchar)cp));
            }
            if (rep.empty())
            {
                out += in[i];
                continue;
            }
            out += rep;
            i = semi;
        }
        return out;
    }

    std::string cleanText(std::string s)
    {
        const std::string cdata_open = "<![CDATA[";
        if (s.compare(0, cdata_open.size(), cdata_open) == 0)
        {
            s = s.substr(cdata_open.size());
            const size_t end = s.rfind("]]>");
            if (end != std::string::npos) s = s.substr(0, end);
        }
        else
        {
            s = decodeEntities(s);
        }
        // drop any markup and squeeze whitespace
        std::string out;
        bool tag = false, space = false;
        for (char c : s)
        {
            if (c == '<') { tag = true; continue; }
            if (c == '>') { tag = false; continue; }
            if (tag) continue;
            if (std::isspace((unsigned char)c)) { space = !out.empty(); continue; }
            if (space) { out += ' '; space = false; }
            out += c;
        }
        return out;
    }

    // "Sat, 05 Dec 2026 14:00:00 GMT" or "... +0000" -> seconds since the epoch (0 if unreadable)
    F64 parseRfc822(const std::string& s)
    {
        static const char* MONTHS[] = { "jan","feb","mar","apr","may","jun","jul","aug","sep","oct","nov","dec" };
        std::istringstream in(s.find(',') != std::string::npos ? s.substr(s.find(',') + 1) : s);
        int day = 0, year = 0, hh = 0, mm = 0, ss = 0;
        std::string mon, time, zone;
        if (!(in >> day >> mon >> year >> time)) return 0.0;
        in >> zone;
        if (sscanf(time.c_str(), "%d:%d:%d", &hh, &mm, &ss) < 2) return 0.0;
        int month = 0;
        for (int i = 0; i < 12; ++i)
        {
            if (mon.size() >= 3 && std::tolower((unsigned char)mon[0]) == MONTHS[i][0]
                && std::tolower((unsigned char)mon[1]) == MONTHS[i][1] && std::tolower((unsigned char)mon[2]) == MONTHS[i][2])
            {
                month = i + 1;
            }
        }
        if (!month || year < 1970) return 0.0;
        // days from civil (Howard Hinnant)
        const int y = year - (month <= 2);
        const int era = (y >= 0 ? y : y - 399) / 400;
        const unsigned yoe = (unsigned)(y - era * 400);
        const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
        const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        const long days = (long)era * 146097 + (long)doe - 719468;
        F64 t = (F64)days * 86400.0 + hh * 3600 + mm * 60 + ss;
        if (zone.size() == 5 && (zone[0] == '+' || zone[0] == '-'))
        {
            const int off = std::atoi(zone.substr(1, 2).c_str()) * 3600 + std::atoi(zone.substr(3, 2).c_str()) * 60;
            t -= zone[0] == '+' ? off : -off;
        }
        return t;
    }

    LLSD parseRss(const std::string& xml, const std::string& source)
    {
        LLSD items = LLSD::emptyArray();
        size_t pos = 0;
        while (items.size() < (S32)PER_FEED)
        {
            const size_t a = xml.find("<item", pos);
            if (a == std::string::npos) break;
            const size_t b = xml.find("</item>", a);
            if (b == std::string::npos) break;
            const std::string item = xml.substr(a, b - a);
            pos = b + 7;

            std::string title = cleanText(between(item, "<title", "</title>"));
            if (source == "Etsy")
            {
                const size_t bar = title.find(" | ");      // Etsy titles carry keyword tails after " | "
                if (bar != std::string::npos && bar > 10) title = title.substr(0, bar);
            }
            const std::string link = cleanText(between(item, "<link", "</link>"));
            if (title.empty() || (link.rfind("https://", 0) != 0 && link.rfind("http://", 0) != 0)) continue;
            LLSD it;
            it["source"] = source;
            it["title"] = title.size() > 140 ? title.substr(0, 137) + "..." : title;
            it["link"] = link;
            it["date"] = parseRfc822(cleanText(between(item, "<pubDate", "</pubDate>")));
            items.append(it);
        }
        return items;
    }

    void writePage(const std::string& packaged, const LLSD& cache)
    {
        std::string html = readFile(packaged);
        const size_t head = html.find("</head>");
        if (html.empty() || head == std::string::npos) return;
        std::string json = boost::json::serialize(LlsdToJson(cache["items"]));
        // keep "</script>" in a title from ending the script early
        for (size_t p = json.find("</"); p != std::string::npos; p = json.find("</", p + 3)) json.replace(p, 2, "<\\/");
        html.insert(head, "<script>window.MELTONIAN_FEED=" + json + ";</script>\n");
        writeFile(pagePath(), html);
    }

    void refresh(const std::string& packaged)
    {
        if (sFetching) return;
        sFetching = true;
        LLCoros::instance().launch("MeltonianFeed", [packaged]()
        {
            LLSD all = LLSD::emptyArray();
            for (const Feed& feed : FEEDS)
            {
                auto adapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("MeltonianFeed", LLCore::HttpRequest::DEFAULT_POLICY_ID);
                LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
                LLCore::HttpOptions::ptr_t options = std::make_shared<LLCore::HttpOptions>();
                options->setTimeout(20);
                options->setTransferTimeout(30);
                options->setFollowRedirects(true);
                options->setRetries(0);
                LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
                headers->append("User-Agent", "Mozilla/5.0 (Meltonian Viewer feed reader)");
                headers->append("Accept", "application/rss+xml, application/xml;q=0.9, */*;q=0.5");

                LLSD result = adapter->getRawAndSuspend(request, feed.url, options, headers);
                if (LLApp::isExiting())
                {
                    sFetching = false;
                    return;
                }
                LLSD http = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
                if (!LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(http)) continue;   // that feed is skipped this time
                const LLSD::Binary& raw = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
                if (raw.empty() || raw.size() > 4 * 1024 * 1024) continue;
                const LLSD items = parseRss(std::string(raw.begin(), raw.end()), feed.source);
                for (const auto& it : llsd::inArray(items)) all.append(it);
            }
            sFetching = false;

            LLSD cache = loadCache();
            if (!cache.isMap()) cache = LLSD::emptyMap();
            cache["checked"] = nowSecs();
            if (all.size() > 0)
            {
                std::vector<LLSD> sorted;
                for (const auto& it : llsd::inArray(all)) sorted.push_back(it);
                std::stable_sort(sorted.begin(), sorted.end(),
                                 [](const LLSD& a, const LLSD& b) { return a["date"].asReal() > b["date"].asReal(); });
                LLSD items = LLSD::emptyArray();
                for (size_t i = 0; i < sorted.size() && i < MAX_ITEMS; ++i) items.append(sorted[i]);
                const bool changed = boost::json::serialize(LlsdToJson(items)) != boost::json::serialize(LlsdToJson(cache["items"]));
                cache["items"] = items;
                if (changed) cache["stamp"] = llformat("%.0f", nowSecs());
            }
            writeFile(cachePath(), boost::json::serialize(LlsdToJson(cache)));
            if (cache["items"].size() > 0)
            {
                writePage(packaged, cache);
                FSPanelLogin::loadLoginPage();      // shows the new list if the login screen is still up
            }
        });
    }
}

// static
std::string FSMeltonianFeed::loginPage(const std::string& packaged)
{
    if (!gSavedSettings.getBOOL("MeltonianLoginFeed")) return packaged;
    const LLSD cache = loadCache();
    if (!cache.isMap() || nowSecs() - cache["checked"].asReal() > REFRESH_SECS) refresh(packaged);
    if (cache.isMap() && cache["items"].size() > 0)
    {
        writePage(packaged, cache);     // the packaged page may be newer than the last copy
        if (LLFile::isfile(pagePath())) return pagePath();
    }
    return packaged;
}

// static
std::string FSMeltonianFeed::stamp()
{
    const LLSD cache = loadCache();
    return cache.isMap() ? cache["stamp"].asString() : std::string();
}
