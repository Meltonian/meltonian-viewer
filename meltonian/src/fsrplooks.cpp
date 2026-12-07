/**
 * @file fsrplooks.cpp
 * @brief Character looks for RP Assist: outfits from My Outfits, matched by name.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fsrplooks.h"

#include "llappearancemgr.h"
#include "llinventorymodel.h"
#include "llinventoryobserver.h"
#include "llviewercontrol.h"
#include "llviewerinventory.h"
#include "llviewerjointattachment.h"
#include "llviewerobject.h"
#include "llvoavatarself.h"
#include "lldate.h"

#include <algorithm>
#include <cctype>

namespace
{
    F64 nowSecs() { return LLDate::now().secondsSinceEpoch(); }

    std::string trim(std::string s)
    {
        LLStringUtil::trim(s);
        return s;
    }

    std::string lower(std::string s)
    {
        LLStringUtil::toLower(s);
        return s;
    }

    bool iequals(const std::string& a, const std::string& b) { return lower(a) == lower(b); }

    std::vector<std::string> splitList(const std::string& csv)
    {
        std::vector<std::string> out;
        std::string cur;
        for (char c : csv + ",")
        {
            if (c == ',' || c == ';' || c == '\n')
            {
                cur = trim(cur);
                if (!cur.empty()) out.push_back(lower(cur));
                cur.clear();
            }
            else
            {
                cur += c;
            }
        }
        return out;
    }
}

// Refreshes look lists when anything in My Outfits changes.
class FSRPLooksObserver : public LLInventoryObserver
{
public:
    void changed(U32 mask) override
    {
        if (mask & (LABEL | ADD | REMOVE | STRUCTURE | INTERNAL))
        {
            if (FSRPLooks::instanceExists()) FSRPLooks::instance().inventoryChanged();
        }
    }
};

FSRPLooks::FSRPLooks()
{
    mObserver = std::make_unique<FSRPLooksObserver>();
    gInventory.addObserver(mObserver.get());
}

FSRPLooks::~FSRPLooks()
{
    if (mObserver) gInventory.removeObserver(mObserver.get());
}

void FSRPLooks::inventoryChanged()
{
    mChanged();
}

void FSRPLooks::setStatus(const std::string& s)
{
    mStatus = s;
    mChanged();
}

// static
bool FSRPLooks::parse(const std::string& folder_in, Look& out)
{
    std::string s = trim(folder_in);
    out.folder = folder_in;
    out.tag.clear();
    out.name.clear();
    out.label = s;
    out.addon = false;
    if (!s.empty() && s[0] == '[')
    {
        const size_t close = s.find(']');
        if (close != std::string::npos && close > 1 && close < 40)
        {
            out.tag = trim(s.substr(1, close - 1));
            s = trim(s.substr(close + 1));
        }
    }
    // the first " - " or " + " splits name and look (names may contain hyphens, e.g. Jean-Luc)
    size_t dash = s.find(" - ");
    size_t plus = s.find(" + ");
    const size_t cut = std::min(dash, plus);
    if (cut == std::string::npos || cut == 0) return false;
    out.name = trim(s.substr(0, cut));
    out.label = trim(s.substr(cut + 3));
    out.addon = cut == plus;
    if (out.name.empty() || out.label.empty())
    {
        out.name.clear();
        out.label = trim(folder_in);
        return false;
    }
    return true;
}

// static
std::string FSRPLooks::tagOf(const LLSD& profile)
{
    std::string t = trim(profile["outfit_tag"].asString());
    if (t.size() >= 2 && t.front() == '[' && t.back() == ']') t = trim(t.substr(1, t.size() - 2));
    return t;
}

// static
std::string FSRPLooks::nameOf(const LLSD& profile)
{
    std::string n = trim(profile["outfit_name"].asString());
    if (n.empty()) n = trim(profile["character_name"].asString());
    return n;
}

std::vector<FSRPLooks::Look> FSRPLooks::allOutfits(bool& loading) const
{
    loading = false;
    std::vector<Look> out;
    const LLUUID root = gInventory.findCategoryUUIDForType(LLFolderType::FT_MY_OUTFITS);
    if (root.isNull())
    {
        loading = true;
        return out;
    }
    LLViewerInventoryCategory* root_cat = gInventory.getCategory(root);
    if (!root_cat || root_cat->getVersion() == LLViewerInventoryCategory::VERSION_UNKNOWN)
    {
        loading = true;
        gInventory.fetchDescendentsOf(root);
    }
    LLInventoryModel::cat_array_t* cats = nullptr;
    LLInventoryModel::item_array_t* items = nullptr;
    gInventory.getDirectDescendentsOf(root, cats, items);
    if (!cats) return out;
    for (const auto& cat : *cats)
    {
        if (!cat) continue;
        Look l;
        parse(cat->getName(), l);
        l.id = cat->getUUID();
        out.push_back(l);
    }
    std::sort(out.begin(), out.end(), [](const Look& a, const Look& b)
    {
        if (a.filed() != b.filed()) return a.filed();                    // filed first
        if (!iequals(a.tag, b.tag)) return lower(a.tag) < lower(b.tag);
        if (!iequals(a.name, b.name)) return lower(a.name) < lower(b.name);
        if (a.addon != b.addon) return !a.addon;                         // looks before add-ons
        return lower(a.label) < lower(b.label);
    });
    return out;
}

std::vector<FSRPLooks::Look> FSRPLooks::looksFor(const LLSD& profile, bool all_sims, bool& loading) const
{
    std::vector<Look> out;
    const std::vector<Look> all = allOutfits(loading);
    if (!profile.isMap()) return out;
    const std::string tag = tagOf(profile);
    const std::string name = nameOf(profile);
    if (name.empty()) return out;
    for (const Look& l : all)
    {
        if (!l.filed() || !iequals(l.name, name)) continue;
        if (!all_sims && !l.tag.empty() && !iequals(l.tag, tag)) continue;
        out.push_back(l);
    }
    return out;
}

bool FSRPLooks::findLook(const LLSD& profile, const std::string& label_in, Look& out) const
{
    std::string label = trim(label_in);
    bool want_addon = false;
    if (!label.empty() && label[0] == '+')
    {
        want_addon = true;
        label = trim(label.substr(1));
    }
    if (label.empty()) return false;
    bool loading = false;
    const std::vector<Look> looks = looksFor(profile, false, loading);
    const Look* prefix = nullptr;
    for (const Look& l : looks)
    {
        if (want_addon && !l.addon) continue;
        if (iequals(l.label, label))
        {
            out = l;
            return true;
        }
        if (!prefix && lower(l.label).rfind(lower(label), 0) == 0) prefix = &l;
    }
    if (prefix)
    {
        out = *prefix;
        return true;
    }
    return false;
}

bool FSRPLooks::findByFolder(const std::string& folder, Look& out) const
{
    if (trim(folder).empty()) return false;
    bool loading = false;
    for (const Look& l : allOutfits(loading))
    {
        if (iequals(trim(l.folder), trim(folder)))
        {
            out = l;
            return true;
        }
    }
    return false;
}

// Attachments to keep through a replace: every HUD, plus anything whose name matches RPAssistKeepWorn.
std::vector<LLUUID> FSRPLooks::keptAttachments() const
{
    std::vector<LLUUID> out;
    if (!isAgentAvatarValid()) return out;
    const bool keep_huds = gSavedSettings.getBOOL("RPAssistKeepHUDs");
    const std::vector<std::string> patterns = splitList(gSavedSettings.getString("RPAssistKeepWorn"));
    for (const auto& point : gAgentAvatarp->mAttachmentPoints)
    {
        LLViewerJointAttachment* att = point.second;
        if (!att) continue;
        for (const auto& obj : att->mAttachedObjects)
        {
            if (!obj) continue;
            const LLUUID item_id = obj->getAttachmentItemID();
            if (item_id.isNull()) continue;
            bool keep = keep_huds && att->getIsHUDAttachment();
            if (!keep && !patterns.empty())
            {
                if (const LLViewerInventoryItem* item = gInventory.getItem(item_id))
                {
                    const std::string name = lower(item->getName());
                    keep = std::any_of(patterns.begin(), patterns.end(),
                                       [&](const std::string& p) { return name.find(p) != std::string::npos; });
                }
            }
            if (keep) out.push_back(item_id);
        }
    }
    return out;
}

bool FSRPLooks::wear(const Look& look)
{
    if (look.addon) return add(look);
    if (mBusy)
    {
        setStatus("Still changing into " + mWearing + "...");
        return false;
    }
    LLViewerInventoryCategory* cat = gInventory.getCategory(look.id);
    if (!cat)
    {
        setStatus("That outfit isn't in My Outfits any more.");
        return false;
    }
    if (LLAppearanceMgr::instance().isOutfitLocked())
    {
        setStatus("Your outfit is still changing; try again in a moment.");
        return false;
    }
    mKeep = keptAttachments();
    mBusy = true;
    mStarted = nowSecs();
    mRestoreTries = 0;
    mWearing = look.label;
    LLAppearanceMgr::instance().wearInventoryCategory(cat, false, false);   // replace: the viewer's own Replace Outfit
    setStatus("Changing into " + look.label + "...");
    return true;
}

bool FSRPLooks::add(const Look& look)
{
    if (!gInventory.getCategory(look.id))
    {
        setStatus("That outfit isn't in My Outfits any more.");
        return false;
    }
    LLAppearanceMgr::instance().addCategoryToCurrentOutfit(look.id);
    setStatus("Added " + look.label + ".");
    return true;
}

bool FSRPLooks::takeOff(const Look& look)
{
    if (!gInventory.getCategory(look.id))
    {
        setStatus("That outfit isn't in My Outfits any more.");
        return false;
    }
    LLAppearanceMgr::instance().takeOffOutfit(look.id);
    setStatus("Took off " + look.label + ".");
    return true;
}

void FSRPLooks::onTick()
{
    if (!mBusy) return;
    const F64 elapsed = nowSecs() - mStarted;
    if (elapsed < 4.0 || LLAppearanceMgr::instance().isOutfitLocked()) return;
    if (!isAgentAvatarValid())
    {
        mBusy = false;
        return;
    }
    std::vector<LLUUID> missing;
    for (const LLUUID& id : mKeep)
    {
        if (!gAgentAvatarp->isWearingAttachment(id) && gInventory.getItem(id)) missing.push_back(id);
    }
    if (missing.empty() || mRestoreTries >= 2 || elapsed > 60.0)
    {
        mBusy = false;
        mKeep.clear();
        setStatus(missing.empty() ? "Now wearing " + mWearing + "."
                                  : "Now wearing " + mWearing + llformat(". %d kept item(s) couldn't be put back.", (S32)missing.size()));
        return;
    }
    if (elapsed > 4.0 + 6.0 * mRestoreTries)
    {
        ++mRestoreTries;
        LLAppearanceMgr::instance().wearItemsOnAvatar(missing, true, false);   // add back, never replacing
    }
}
