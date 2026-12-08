/**
 * @file fsfloatermeltonianabout.cpp
 * @brief Help > About Meltonian: The Meltonian's writing, books, shop and support links.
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
#include "fsfloatermeltonianabout.h"

#include "llbutton.h"
#include "llweb.h"

namespace
{
    struct Link { const char* button; const char* url; };

    // One "Open" button per row in floater_fs_meltonian_about.xml
    const Link LINKS[] = {
        { "open_substack", "https://substack.com/@meltonian" },
        { "open_medium",   "https://medium.com/@meltonian" },
        { "open_kdp",      "https://www.amazon.com/stores/Meltonian-Technical/author/B0GPFGK7Y9" },
        { "open_etsy",     "https://www.etsy.com/shop/Meltonian" },
        { "open_folklorica", "https://marketplace.secondlife.com/stores/156008" },
        { "open_news",     "https://optimistic-mover-9468.kit.com/3bd6dea123" },
        { "open_patreon",  "https://www.patreon.com/c/Meltonian" },
        { "open_coffee",   "https://buymeacoffee.com/jryvn1ayb" },
    };
}

FSFloaterMeltonianAbout::FSFloaterMeltonianAbout(const LLSD& key)
    : LLFloater(key)
{
}

bool FSFloaterMeltonianAbout::postBuild()
{
    for (const Link& link : LINKS)
    {
        if (LLButton* btn = findChild<LLButton>(link.button))
        {
            const std::string url(link.url);
            btn->setCommitCallback([url](LLUICtrl*, const LLSD&) { LLWeb::loadURLExternal(url); });
            btn->setToolTip(url);
        }
    }
    return true;
}

bool FSFloaterMeltonianAbout::handleToolTip(S32 x, S32 y, MASK mask)
{
    return FSMeltonianTips::handleToolTip(this, x, y, mask) || LLFloater::handleToolTip(x, y, mask);
}
