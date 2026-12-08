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

class LLView;

namespace FSMeltonianTips
{
    // Call from a floater's handleToolTip(). Returns true when it handled (or suppressed) the tooltip;
    // false means "not ours", so the caller falls back to the normal handling.
    bool handleToolTip(LLView* root, S32 x, S32 y, MASK mask);
}
