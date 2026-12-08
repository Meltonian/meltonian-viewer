/**
 * @file fsfloatermeltonianabout.h
 * @brief Help > About Meltonian: The Meltonian's writing, books, shop and support links.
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

class FSFloaterMeltonianAbout : public LLFloater
{
public:
    explicit FSFloaterMeltonianAbout(const LLSD& key);
    bool postBuild() override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;   // Meltonian tooltip timing
};
