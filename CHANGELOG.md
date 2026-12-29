# Changelog

What's new and fixed in each Meltonian Viewer release, newest first. Builds marked *test* are pre-releases for testers.

Found a problem? [Report it on GitHub](https://github.com/Meltonian/meltonian-viewer/issues/new/choose), or use **Roleplay > Report a problem** in the viewer.

## Unreleased

### New

### Changed

### Fixed

## v2026.12.29-1228 (December 29, 2026)

### Fixed
- Speaker colours: several people could get the same or very similar colour. There are now twelve clearly different colours, given out in the order people first post, so the first twelve speakers all differ.

## v2026.12.29 (December 29, 2026)

The test build test-20261228-1242 is now the main download, with no other changes: see below.

## test-20261228-1242 (test, December 28, 2026)

### New
- **Character applications**: an Application tab in RP Assist (and **Roleplay > Character application**) for the written application most RP sims want before a character can play. Pick the sim's template, work through a checklist of missing, short or too-long answers, add your own pictures with captions, and send it as a Word (.docx) file, as Discord-sized messages or one answer at a time. Track it from Draft to Submitted, Changes requested, Approved and Active, with admin notes and a copy of each version you sent.
- **RP pop-out window**: a small window with Scene, Post and Highlights tabs to keep beside the world view while you play. Open it with the **Pop out** buttons or **Roleplay > RP pop-out window**.
- **Speaker colours**: each poster's whole post in the Scene log is in their own colour, not just their name.
- **Mentions of your character** (full name, first name or an alias) are highlighted in yellow in the Scene log, and the post gets a ★. The alert bar, a notice and the pop-out's Scene tab say who named you.
- **AI controls are marked ✦ in purple**, and greyed out until an AI service is set up, with a tooltip saying how.
- **Tooltips on every tab** of RP Assist and the pop-out window.
- **Help > About** links to the user guide on Medium and to bug reports.

### Changed
- Built on newer Firestorm code (December 16, 2026), with Firestorm's latest fixes, including an NVIDIA driver crash on shutdown and inventory freezes.
- The RP Assist window scrolls when it's shorter than its contents and stays on screen, so it fits laptop screens. The Builder's fields always have a scroll bar.
- Help > About and About Meltonian describe the current features, and say AI requests go to the AI service you choose.

### Fixed
- AI requests failed with "Request failed (HTTP 1)" or "(HTTP 0)" even with a valid key.
- Tooltip text was white on light blue and hard to read; it's black now.
- Buttons at the bottom of the Builder and Characters tabs could be missing, and fields ran off the bottom of the window.
- Colours never showed in the Scene and Highlights logs.
- **Export file** on the Builder failed for a character that hadn't been saved yet.

## test-20261207-1537 (test, December 7, 2026)

### New
- **Roleplay menu** next to Help, with every RP Assist tab, the outfit organizer, RP in this region, test mode, settings and links to the user guide, the RP Titler, updates and bug reports.
- **More AI services**: Anthropic, OpenAI, Google Gemini, OpenRouter, or a model on your own PC (Ollama, LM Studio). Choose on RP Assist's Settings tab.
- **Tooltips** across RP Assist, the outfit organizer and About Meltonian, after a delay you choose (default 1.5 seconds).

## test-20261207-1124 (test, December 7, 2026)

First test build.

### New
- **RP Assist** window: scene roster (who's here, who posted last, who's typing), turn alerts, post length counter and a continuity check before you post.
- **Character Builder**: build a character sheet by hand or with AI help.
- **Looks**: outfit folders named `[Sim] Character - Look` (or `[Sim] Character + Item` for add-ons). Picking a character wears their default look for that sim; `/look` and `/look off` switch from chat.
- **Outfit organizer** (`/outfits`, or RP Assist's Looks tab): filter by sim tag, search, wear, add or take off several at once, rename, bulk-tag.
- **RP chat channels**: `/4` emote as your character, `/3` narrate, `/5 Name:` speak as anyone, `/rp on` per sim.
- **Claude bridge** for scene help, scripts and objects.
- New name, water theme, login page with news from The Meltonian, and an About Meltonian window.

The AI features are optional: nothing goes to an AI service unless you add your own API key.
