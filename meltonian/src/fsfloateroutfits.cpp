/**
 * @file fsfloateroutfits.cpp
 * @brief Outfit organizer (see fsfloateroutfits.h).
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fsmeltoniantips.h"
#include "fsfloateroutfits.h"

#include "fsrplooks.h"
#include "llbutton.h"
#include "llcombobox.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "lllineeditor.h"
#include "llscrolllistctrl.h"
#include "llscrolllistitem.h"
#include "lltextbox.h"

#include <set>

namespace
{
    const char* FILTER_ALL = "*all";
    const char* FILTER_UNFILED = "*unfiled";
    const char* FILTER_UNTAGGED = "*untagged";

    std::string lower(std::string s)
    {
        LLStringUtil::toLower(s);
        return s;
    }

    std::string trim(std::string s)
    {
        LLStringUtil::trim(s);
        return s;
    }

    // "[GoT] Ulisso - Court" from its parts; an outfit with no character name keeps just its label.
    std::string compose(const std::string& tag, const std::string& name, const std::string& label, bool addon)
    {
        std::string out = tag.empty() ? std::string() : "[" + tag + "] ";
        if (name.empty()) return out + label;
        return out + name + (addon ? " + " : " - ") + label;
    }

    // the folder name with its [tag] removed
    std::string withoutTag(const std::string& folder)
    {
        std::string s = trim(folder);
        if (!s.empty() && s[0] == '[')
        {
            const size_t close = s.find(']');
            if (close != std::string::npos && close < 40) s = trim(s.substr(close + 1));
        }
        return s;
    }
}

FSFloaterOutfits::FSFloaterOutfits(const LLSD& key) : LLFloater(key)
{
}

FSFloaterOutfits::~FSFloaterOutfits()
{
    mLooksConnection.disconnect();
}

bool FSFloaterOutfits::postBuild()
{
    mList = getChild<LLScrollListCtrl>("org_list");
    mFilter = getChild<LLComboBox>("org_filter");
    mSearch = getChild<LLLineEditor>("org_search");
    mStatus = getChild<LLTextBox>("org_status");

    LLComboBox* kind = getChild<LLComboBox>("org_kind");
    kind->add("Look (replace)", LLSD("look"));
    kind->add("Add-on (add)", LLSD("addon"));
    kind->selectFirstItem();

    mFilter->setCommitCallback([this](LLUICtrl*, const LLSD&) { refreshList(); });
    mSearch->setKeystrokeCallback([](LLLineEditor*, void* self) { static_cast<FSFloaterOutfits*>(self)->refreshList(); }, this);
    mList->setCommitOnSelectionChange(true);
    mList->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSelect(); });
    mList->setDoubleClickCallback([this]() { onWear(false); });
    getChild<LLButton>("org_wear_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWear(false); });
    getChild<LLButton>("org_add_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWear(true); });
    getChild<LLButton>("org_off_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTakeOff(); });
    getChild<LLButton>("org_rename_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRename(); });
    getChild<LLButton>("org_tag_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSetTag(); });

    mLooksConnection = FSRPLooks::instance().setChangedCallback([this]()
    {
        if (!FSRPLooks::instance().status().empty()) setStatus(FSRPLooks::instance().status());
        mDirty = true;
    });
    refreshFilter();
    refreshList();
    return true;
}

void FSFloaterOutfits::onOpen(const LLSD& key)
{
    refreshFilter();
    refreshList();
}

void FSFloaterOutfits::draw()
{
    // outfits change as they load or get renamed: refresh at most once a second
    if (mDirty && mRefreshTimer.getElapsedTimeF32() > 1.f)
    {
        mRefreshTimer.reset();
        refreshFilter();
        refreshList();
    }
    LLFloater::draw();
}

void FSFloaterOutfits::setStatus(const std::string& text)
{
    mStatus->setText(text);
}

void FSFloaterOutfits::refreshFilter()
{
    const std::string keep = mFilter->getValue().asString();
    bool loading = false;
    std::set<std::string> tags;
    std::map<std::string, std::string> shown;  // lowercase -> as written
    for (const FSRPLooks::Look& l : FSRPLooks::instance().allOutfits(loading))
    {
        if (!l.tag.empty() && !shown.count(lower(l.tag))) shown[lower(l.tag)] = l.tag;
    }
    mFilter->removeall();
    mFilter->add("All outfits", LLSD(FILTER_ALL));
    for (const auto& t : shown) mFilter->add("[" + t.second + "]", LLSD(t.second));
    mFilter->add("No sim tag", LLSD(FILTER_UNTAGGED));
    mFilter->add("Not filed yet", LLSD(FILTER_UNFILED));
    if (!keep.empty() && mFilter->selectByValue(LLSD(keep))) return;
    mFilter->selectFirstItem();
}

void FSFloaterOutfits::refreshList()
{
    mDirty = false;
    const std::string filter = mFilter->getValue().asString();
    const std::string search = lower(trim(mSearch->getText()));
    std::set<std::string> keep_sel;
    for (const LLUUID& id : selectedIds()) keep_sel.insert(id.asString());

    bool loading = false;
    const std::vector<FSRPLooks::Look> all = FSRPLooks::instance().allOutfits(loading);
    mList->deleteAllItems();
    S32 shown = 0, unfiled = 0;
    for (const FSRPLooks::Look& l : all)
    {
        if (!l.filed()) ++unfiled;
        if (filter == FILTER_UNFILED && l.filed()) continue;
        if (filter == FILTER_UNTAGGED && !l.tag.empty()) continue;
        if (filter != FILTER_ALL && filter != FILTER_UNFILED && filter != FILTER_UNTAGGED && lower(l.tag) != lower(filter)) continue;
        if (!search.empty() && lower(l.folder).find(search) == std::string::npos) continue;

        LLSD row;
        row["value"] = l.id.asString();
        row["columns"][0]["column"] = "tag";
        row["columns"][0]["value"] = l.tag.empty() ? std::string() : "[" + l.tag + "]";
        row["columns"][1]["column"] = "name";
        row["columns"][1]["value"] = l.name;
        row["columns"][2]["column"] = "look";
        row["columns"][2]["value"] = l.label;
        row["columns"][3]["column"] = "kind";
        row["columns"][3]["value"] = !l.filed() ? "not filed" : (l.addon ? "add-on" : "look");
        if (LLScrollListItem* item = mList->addElement(row))
        {
            if (!l.filed())
            {
                if (LLScrollListCell* cell = item->getColumn(3)) cell->setColor(LLColor4(1.f, 0.72f, 0.3f, 1.f));
            }
            if (keep_sel.count(l.id.asString())) item->setSelected(true);
        }
        ++shown;
    }
    if (shown == 0) mList->setCommentText(loading ? "Outfits are still loading..." : "No outfits match.");
    getChild<LLTextBox>("org_count")->setText(llformat("%d of %d outfits shown, %d not filed yet%s", shown, (S32)all.size(), unfiled,
                                                        loading ? " (still loading)" : ""));
}

std::vector<LLUUID> FSFloaterOutfits::selectedIds() const
{
    std::vector<LLUUID> out;
    if (!mList) return out;
    for (LLScrollListItem* item : mList->getAllSelected())
    {
        out.push_back(LLUUID(item->getValue().asString()));
    }
    return out;
}

void FSFloaterOutfits::onSelect()
{
    const std::vector<LLUUID> ids = selectedIds();
    if (ids.size() != 1) return;
    bool loading = false;
    for (const FSRPLooks::Look& l : FSRPLooks::instance().allOutfits(loading))
    {
        if (l.id != ids[0]) continue;
        getChild<LLLineEditor>("org_tag")->setText(l.tag);
        getChild<LLLineEditor>("org_name")->setText(l.name);
        getChild<LLLineEditor>("org_look")->setText(l.label);
        getChild<LLComboBox>("org_kind")->selectByValue(LLSD(l.addon ? "addon" : "look"));
        return;
    }
}

void FSFloaterOutfits::onWear(bool add)
{
    const std::vector<LLUUID> ids = selectedIds();
    if (ids.empty())
    {
        setStatus("Pick an outfit first.");
        return;
    }
    bool loading = false;
    const std::vector<FSRPLooks::Look> all = FSRPLooks::instance().allOutfits(loading);
    for (const LLUUID& id : ids)
    {
        for (const FSRPLooks::Look& l : all)
        {
            if (l.id != id) continue;
            if (add || l.addon) FSRPLooks::instance().add(l);
            else if (ids.size() == 1) FSRPLooks::instance().wear(l);
            else setStatus("Wear one full look at a time; use Add for several.");
        }
    }
}

void FSFloaterOutfits::onTakeOff()
{
    bool loading = false;
    const std::vector<FSRPLooks::Look> all = FSRPLooks::instance().allOutfits(loading);
    for (const LLUUID& id : selectedIds())
    {
        for (const FSRPLooks::Look& l : all)
        {
            if (l.id == id) FSRPLooks::instance().takeOff(l);
        }
    }
}

void FSFloaterOutfits::onRename()
{
    const std::vector<LLUUID> ids = selectedIds();
    if (ids.size() != 1)
    {
        setStatus("Pick one outfit to rename (use Set sim tag for several).");
        return;
    }
    std::string tag = trim(getChild<LLLineEditor>("org_tag")->getText());
    if (tag.size() >= 2 && tag.front() == '[' && tag.back() == ']') tag = trim(tag.substr(1, tag.size() - 2));
    const std::string name = trim(getChild<LLLineEditor>("org_name")->getText());
    const std::string label = trim(getChild<LLLineEditor>("org_look")->getText());
    const bool addon = getChild<LLComboBox>("org_kind")->getValue().asString() == "addon";
    if (label.empty())
    {
        setStatus("Give the look a name, such as Court or Longsword.");
        return;
    }
    if (name.find(" - ") != std::string::npos || name.find(" + ") != std::string::npos)
    {
        setStatus("The character name can't contain \" - \" or \" + \".");
        return;
    }
    const std::string folder = compose(tag, name, label, addon);
    rename_category(&gInventory, ids[0], folder);
    setStatus("Renamed to \"" + folder + "\".");
    mDirty = true;
}

void FSFloaterOutfits::onSetTag()
{
    const std::vector<LLUUID> ids = selectedIds();
    if (ids.empty())
    {
        setStatus("Select the outfits to tag (Ctrl-click or Shift-click for several).");
        return;
    }
    std::string tag = trim(getChild<LLLineEditor>("org_tag")->getText());
    if (tag.size() >= 2 && tag.front() == '[' && tag.back() == ']') tag = trim(tag.substr(1, tag.size() - 2));
    S32 n = 0;
    for (const LLUUID& id : ids)
    {
        LLViewerInventoryCategory* cat = gInventory.getCategory(id);
        if (!cat) continue;
        const std::string rest = withoutTag(cat->getName());
        const std::string folder = tag.empty() ? rest : "[" + tag + "] " + rest;
        if (folder == cat->getName()) continue;
        rename_category(&gInventory, id, folder);
        ++n;
    }
    setStatus(tag.empty() ? llformat("Removed the sim tag from %d outfit(s).", n)
                          : llformat("Tagged %d outfit(s) ", n) + "[" + tag + "].");
    mDirty = true;
    refreshFilter();
}

bool FSFloaterOutfits::handleToolTip(S32 x, S32 y, MASK mask)
{
    return FSMeltonianTips::handleToolTip(this, x, y, mask) || LLFloater::handleToolTip(x, y, mask);
}
