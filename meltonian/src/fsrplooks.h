/**
 * @file fsrplooks.h
 * @brief Character looks for RP Assist: outfits from My Outfits, matched by name.
 *
 * Outfit folders named "[Tag] Name - Look" are a character's full looks (worn as a
 * replace); "[Tag] Name + Item" are add-ons (weapons, hair, cloaks), added on top.
 * [Tag] is the short sim tag set on the character; outfits with no tag count for
 * every sim. Nothing is stored about the outfits themselves: renaming a folder is
 * all it takes to file it. A replace keeps HUDs and your RP titler on.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#pragma once

#include "llsingleton.h"
#include "llsd.h"
#include "lluuid.h"

#include <boost/signals2.hpp>
#include <memory>
#include <string>
#include <vector>

class FSRPLooksObserver;

class FSRPLooks : public LLSingleton<FSRPLooks>
{
    LLSINGLETON(FSRPLooks);
    ~FSRPLooks();

public:
    struct Look
    {
        LLUUID      id;             // the outfit folder
        std::string folder;         // its full name
        std::string tag;            // "GoT" (no brackets), "" for none
        std::string name;           // character part, "" when the name doesn't follow the pattern
        std::string label;          // "Court", or the whole folder name when unfiled
        bool        addon = false;  // "+" item: added, never replacing
        bool        filed() const { return !name.empty(); }
    };

    typedef boost::signals2::signal<void()> changed_signal_t;
    boost::signals2::connection setChangedCallback(const changed_signal_t::slot_type& cb) { return mChanged.connect(cb); }

    // "[GoT] Ulisso - Court" -> tag GoT, name Ulisso, label Court. Returns false for names that don't follow it.
    static bool parse(const std::string& folder, Look& out);
    static std::string tagOf(const LLSD& profile);      // the character's sim tag ("" for none)
    static std::string nameOf(const LLSD& profile);     // name used in outfit names (defaults to the character name)

    // Every outfit in My Outfits, sorted. loading: some outfits are still arriving from the server.
    std::vector<Look> allOutfits(bool& loading) const;
    // A character's looks and add-ons: its tag (or untagged) and its name. all_sims: any tag.
    std::vector<Look> looksFor(const LLSD& profile, bool all_sims, bool& loading) const;
    // Find one of the character's looks by label (case-insensitive, prefix allowed). "+label" finds an add-on.
    bool findLook(const LLSD& profile, const std::string& label, Look& out) const;
    bool findByFolder(const std::string& folder, Look& out) const;

    // Wear a look (replace, keeping HUDs and kept items) or add an add-on. Returns false with a reason in status().
    bool wear(const Look& look);
    bool add(const Look& look);
    bool takeOff(const Look& look);
    bool busy() const { return mBusy; }
    const std::string& status() const { return mStatus; }

    // 1 Hz, from FSRPAssist::onTick: puts kept items back after a replace.
    void onTick();
    void inventoryChanged();

private:
    void setStatus(const std::string& s);
    std::vector<LLUUID> keptAttachments() const;

    changed_signal_t mChanged;
    std::unique_ptr<FSRPLooksObserver> mObserver;
    bool                mBusy = false;
    F64                 mStarted = 0.0;
    S32                 mRestoreTries = 0;
    std::vector<LLUUID> mKeep;
    std::string         mWearing;
    std::string         mStatus;
};
