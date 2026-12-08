/**
 * @file fsmeltoniantips.cpp
 * @brief Tooltips for the Meltonian windows. See fsmeltoniantips.h.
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

#include "llfocusmgr.h"
#include "llpanel.h"
#include "llscrolllistctrl.h"
#include "lltextbase.h"
#include "lluictrl.h"
#include "lltooltip.h"
#include "llview.h"
#include "llviewercontrol.h"

bool FSMeltonianTips::handleToolTip(LLView* root, S32 x, S32 y, MASK mask)
{
    if (!root || !gFocusMgr.getAppHasFocus()) return false;

    static LLCachedControl<bool> show_tips(gSavedSettings, "MeltonianShowTooltips", true);
    static LLCachedControl<F32>  delay(gSavedSettings, "MeltonianTooltipDelay", 1.5f);
    if (!show_tips) return true;    // swallow: no tooltips in these windows

    // walk down to the deepest visible view under the cursor, remembering the last one with a tooltip
    LLView* view = root;
    LLView* tipped = nullptr;
    S32 lx = x, ly = y;
    while (view)
    {
        if (!view->getToolTip().empty()) tipped = view;
        LLView* child = view->childFromPoint(lx, ly, false);
        if (!child || child == view || !child->getVisible()) break;
        lx -= child->getRect().mLeft;
        ly -= child->getRect().mBottom;
        view = child;
    }
    // Take over when the control under the cursor carries the tooltip itself, or when the cursor is on
    // an inner part of it (a checkbox's label, a combo's arrow, a spinner's buttons). Lists and text keep
    // their own handling, for cell tooltips and links, as do panels.
    if (!tipped) return false;
    if (tipped != view)
    {
        const bool plain_ctrl = dynamic_cast<LLUICtrl*>(tipped)
            && !dynamic_cast<LLPanel*>(tipped)
            && !dynamic_cast<LLScrollListCtrl*>(tipped)
            && !dynamic_cast<LLTextBase*>(tipped);
        if (!plain_ctrl) return false;
    }

    // once a tooltip is up, moving to the next control shows its tooltip almost at once
    const F32 wait = LLToolTipMgr::instance().toolTipVisible() ? llmin((F32)delay, 0.1f) : llclamp((F32)delay, 0.f, 10.f);
    LLToolTipMgr::instance().show(LLToolTip::Params()
        .message(tipped->getToolTip())
        .sticky_rect(tipped->calcScreenRect())   // leaving the control hides the tooltip
        .delay_time(wait)
        .visible_time_near(3600.f)                // stays while the cursor is on the control
        .visible_time_over(3600.f)
        .visible_time_far(0.f));
    return true;
}
