/**
 * @file fsmeltoniantips.h
 * @brief Tooltips for the Meltonian windows (RP Assist, outfit organizer, About Meltonian):
 *        shown after MeltonianTooltipDelay seconds and kept up while the cursor stays on the
 *        control; MeltonianShowTooltips turns them off.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#pragma once

#include "stdtypes.h"
#include "indra_constants.h"

#include <string>
#include <vector>

class LLView;
class LLTabContainer;

namespace FSMeltonianTips
{
    // Call from a floater's handleToolTip(). Returns true when it handled (or suppressed) the tooltip;
    // false means "not ours", so the caller falls back to the normal handling.
    bool handleToolTip(LLView* root, S32 x, S32 y, MASK mask);

    // Controls that use AI: their labels carry the AI mark (\u2726) in the layout files; this gives
    // them the AI colour, and while no AI service is set up (ready = false) greys them out and
    // starts their tooltips with how to set one up. With ready = true they are enabled again: the
    // caller then applies its own conditions (busy, nothing to refine...).
    void markAI(LLView* root, const std::vector<std::string>& names, bool ready);

    // Tooltips on a tab container's tab buttons, by tab panel name: {panel name, tooltip}.
    void setTabToolTips(LLTabContainer* tabs, const std::vector<std::pair<std::string, std::string>>& tips);
}
