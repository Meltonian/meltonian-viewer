/**
 * @file fsfloateroutfits.h
 * @brief Outfit organizer: every outfit in My Outfits, grouped by sim tag, character and look,
 *        with search, one-click wear/add/take off, and renaming to file outfits.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#pragma once

#include "llfloater.h"
#include "llframetimer.h"

#include <boost/signals2.hpp>
#include <string>
#include <vector>

class LLComboBox;
class LLLineEditor;
class LLScrollListCtrl;
class LLTextBox;

class FSFloaterOutfits : public LLFloater
{
public:
    explicit FSFloaterOutfits(const LLSD& key);
    ~FSFloaterOutfits() override;

    bool postBuild() override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;   // Meltonian tooltip timing
    void onOpen(const LLSD& key) override;
    void draw() override;

private:
    void refreshList();
    void refreshFilter();
    void onSelect();
    void onWear(bool add);
    void onTakeOff();
    void onRename();
    void onSetTag();
    std::vector<LLUUID> selectedIds() const;
    void setStatus(const std::string& text);

    boost::signals2::connection mLooksConnection;
    LLScrollListCtrl* mList = nullptr;
    LLComboBox*       mFilter = nullptr;
    LLLineEditor*     mSearch = nullptr;
    LLTextBox*        mStatus = nullptr;
    bool              mDirty = false;
    LLFrameTimer      mRefreshTimer;
};
