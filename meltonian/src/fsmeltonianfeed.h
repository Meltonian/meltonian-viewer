/**
 * @file fsmeltonianfeed.h
 * @brief "New from The Meltonian" on the login page: the latest Substack, Medium and Etsy posts.
 *
 * The viewer reads the public RSS feeds itself (no server needed), keeps them in
 * <user_settings>/meltonian_feed.json, and writes a copy of the packaged login page with
 * the posts filled in. Refreshed at most every few hours; failures just leave the last list.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#pragma once

#include <string>

class FSMeltonianFeed
{
public:
    // The login page to show: the packaged page with the latest posts written in when there are any,
    // otherwise the packaged page as it is. Starts a background refresh when the list is old.
    static std::string loginPage(const std::string& packaged_page);

    // Changes whenever the list changes, so the login page reloads with the new posts.
    static std::string stamp();
};
