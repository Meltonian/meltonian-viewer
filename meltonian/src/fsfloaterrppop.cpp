/**
 * @file fsfloaterrppop.cpp
 * @brief Meltonian Viewer: a small pop-out window with RP Assist's Scene, Post and Highlights as tabs.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Meltonian Viewer additions.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fsfloaterrppop.h"

#include "fsfloaterrpassist.h"
#include "fsmeltoniantips.h"
#include "fsrpassist.h"
#include "llbutton.h"
#include "llclipboard.h"
#include "llcombobox.h"
#include "llfloaterreg.h"
#include "lllineeditor.h"
#include "llstyle.h"
#include "lluicolortable.h"
#include "lltabcontainer.h"
#include "lltextbox.h"
#include "lltexteditor.h"
#include "llviewercontrol.h"

#include <set>

namespace
{
    LLStyle::Params colored(const LLColor4& c)
    {
        LLStyle::Params p;
        p.color(c);
        p.readonly_color(c);    // read-only logs draw in this one
        return p;
    }

    LLColor4 speakerColor(const std::string& name)
    {
        static LLCachedControl<bool> colors(gSavedSettings, "RPAssistSpeakerColors", true);
        return colors ? FSRPAssist::speakerColor(name) : LLColor4(0.92f, 0.92f, 0.92f, 1.f);
    }

    // A post's text in the scene log: in its colour, with each mention of your character marked like a
    // highlighter (dark text on yellow), so you can spot where you're named in a long post.
    void appendPost(LLTextEditor* log, const std::string& text, const LLColor4& color, bool mark_mentions)
    {
        LLStyle::Params plain;
        plain.color(color);
        plain.readonly_color(color);
        const std::vector<std::pair<size_t, size_t>> spans = mark_mentions
            ? FSRPAssist::instance().mentionSpans(text) : std::vector<std::pair<size_t, size_t>>();
        if (spans.empty())
        {
            log->appendText(text, false, plain);
            return;
        }
        LLStyle::Params marked;
        marked.color(LLColor4(0.08f, 0.08f, 0.08f, 1.f));
        marked.readonly_color(LLColor4(0.08f, 0.08f, 0.08f, 1.f));
        marked.draw_highlight_bg(true);
        marked.highlight_bg_color(LLColor4(1.f, 0.86f, 0.15f, 1.f));
        size_t at = 0;
        for (const auto& [start, end] : spans)
        {
            if (start < at || end > text.size()) continue;
            if (start > at) log->appendText(text.substr(at, start - at), false, plain);
            log->appendText(text.substr(start, end - start), false, marked);
            at = end;
        }
        if (at < text.size()) log->appendText(text.substr(at), false, plain);
    }

    // A speaker's post colour: their name colour, a little lighter so long posts stay easy to read.
    LLColor4 postColor(const std::string& speaker)
    {
        static LLCachedControl<bool> colors(gSavedSettings, "RPAssistSpeakerColors", true);
        if (!colors) return LLColor4(0.92f, 0.92f, 0.92f, 1.f);
        return lerp(FSRPAssist::speakerColor(speaker), LLColor4::white, 0.12f);
    }

    std::string joinNames(const std::set<std::string>& names)
    {
        std::string out;
        for (const auto& n : names) out += (out.empty() ? "" : ", ") + n;
        return out;
    }
}

FSFloaterRPPop::FSFloaterRPPop(const LLSD& key)
    : LLFloater(key)
{
}

FSFloaterRPPop::~FSFloaterRPPop()
{
    mEngineConnection.disconnect();
}

bool FSFloaterRPPop::postBuild()
{
    mTabs = getChild<LLTabContainer>("pop_tabs");
    mSceneLog = getChild<LLTextEditor>("pop_scene_log");
    mSceneInfo = getChild<LLTextBox>("pop_scene_info");
    mHlLog = getChild<LLTextEditor>("pop_hl_log");
    mOptions = getChild<LLComboBox>("pop_options");
    mPost = getChild<LLTextEditor>("pop_post");
    mPostLen = getChild<LLTextBox>("pop_post_len");
    mDraftInfo = getChild<LLTextBox>("pop_draft_info");

    for (const char* name : { "pop_scene_full", "pop_draft_full", "pop_hl_full" })
    {
        getChild<LLButton>(name)->setCommitCallback([this](LLUICtrl*, const LLSD&) { openFull(); });
    }
    mTabs->setCommitCallback([this](LLUICtrl*, const LLSD&) { onEngineChanged(FSRPAssist::CHANGED_ALL); });

    auto do_draft = [this](LLUICtrl*, const LLSD&)
    {
        FSRPAssist::instance().draft(getChild<LLLineEditor>("pop_notes")->getText(), "");
        refreshDraft();
    };
    getChild<LLButton>("pop_draft_btn")->setCommitCallback(do_draft);
    getChild<LLLineEditor>("pop_notes")->setCommitCallback(do_draft);
    getChild<LLLineEditor>("pop_notes")->setCommitOnFocusLost(false);
    mOptions->setCommitCallback([this](LLUICtrl*, const LLSD&) { onOptionSelect(); });
    mPost->setKeystrokeCallback([this](LLTextEditor*) { updatePostLength(); });
    getChild<LLButton>("pop_send_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        const std::string text = mPost->getText();
        if (text.find_first_not_of(" \r\n\t") == std::string::npos) return;
        FSRPAssist::instance().sendInWorld(text, getChild<LLComboBox>("pop_send_mode")->getValue().asString());
    });
    getChild<LLButton>("pop_copy_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        const LLWString w = utf8str_to_wstring(mPost->getText());
        LLClipboard::instance().copyToClipboard(w, 0, (S32)w.size());
    });
    getChild<LLComboBox>("pop_send_mode")->selectFirstItem();

    FSMeltonianTips::setTabToolTips(mTabs, {
        { "pop_scene",      "The scene's in-character posts, newest at the bottom, and who's in it." },
        { "pop_draft",      "Write and send your next post, or \xE2\x9C\xA6 draft options with AI." },
        { "pop_highlights", "\xE2\x9C\xA6 Short AI summaries of the people you watch." } });

    mEngineConnection = FSRPAssist::instance().setChangedCallback([this](U32 what) { onEngineChanged(what); });
    return true;
}

void FSFloaterRPPop::onOpen(const LLSD& key)
{
    FSRPAssist::instance().init();
    selectTab(key.asString());
    refreshScene();
    refreshDraft();
    refreshHighlights();
}

bool FSFloaterRPPop::handleToolTip(S32 x, S32 y, MASK mask)
{
    return FSMeltonianTips::handleToolTip(this, x, y, mask) || LLFloater::handleToolTip(x, y, mask);
}

void FSFloaterRPPop::selectTab(const std::string& which)
{
    if (which == "scene") mTabs->selectTabByName("pop_scene");
    else if (which == "draft") mTabs->selectTabByName("pop_draft");
    else if (which == "highlights") mTabs->selectTabByName("pop_highlights");
}

void FSFloaterRPPop::openFull()
{
    const std::string cur = mTabs->getCurrentPanel() ? mTabs->getCurrentPanel()->getName() : std::string();
    const char* tab = cur == "pop_draft" ? "draft_tab" : cur == "pop_highlights" ? "highlights_tab" : "scene_tab";
    if (auto* rp = LLFloaterReg::showTypedInstance<FSFloaterRPAssist>("fs_rpassist", LLSD(), true)) rp->showTab(tab);
}

void FSFloaterRPPop::onEngineChanged(U32 what)
{
    if (!getVisible() || isMinimized()) return;
    // only the tab on show is redrawn; the others catch up when picked
    const std::string cur = mTabs->getCurrentPanel() ? mTabs->getCurrentPanel()->getName() : std::string();
    if (cur == "pop_scene" && (what & (FSRPAssist::CHANGED_SCENE | FSRPAssist::CHANGED_ROSTER | FSRPAssist::CHANGED_STATUS
                                       | FSRPAssist::CHANGED_ALERT | FSRPAssist::CHANGED_PROFILES))) refreshScene();
    // the post tab keeps up even when hidden, so a new round of options is waiting when you switch to it
    if (what & (FSRPAssist::CHANGED_DRAFT | FSRPAssist::CHANGED_STATUS)) refreshDraft();
    if (cur == "pop_highlights" && (what & (FSRPAssist::CHANGED_HIGHLIGHTS | FSRPAssist::CHANGED_STATUS))) refreshHighlights();
}

// ---------------------------------------------------------------------------- scene

void FSFloaterRPPop::refreshScene()
{
    if (!mSceneLog) return;
    const FSRPAssist& rp = FSRPAssist::instance();
    mSceneLog->clear();
    const LLColor4 dim(0.6f, 0.6f, 0.6f, 1.f);
    const LLColor4 mine(0.55f, 0.75f, 1.0f, 1.f);
    const LLColor4 text_col(0.92f, 0.92f, 0.92f, 1.f);
    std::vector<const FSRPAssist::Entry*> entries = rp.windowEntries();
    const size_t start = entries.size() > 150 ? entries.size() - 150 : 0;
    bool first = true;
    for (size_t i = start; i < entries.size(); ++i)
    {
        const FSRPAssist::Entry& e = *entries[i];
        if (e.ooc) continue;                               // the pop-out is for the story; OOC stays in the full window
        const std::string sep = !e.emote ? ": " : (e.text.rfind("'", 0) == 0 ? "" : " ");
        const bool named = !e.me && !rp.mentionSpans(e.text).empty();
        if (named) mSceneLog->appendText("\xE2\x98\x85 ", !first, colored(LLColor4(1.f, 0.86f, 0.15f, 1.f)));
        const std::string who = e.me ? "(you) " + e.speaker : e.speaker;
        mSceneLog->appendText(who, !first && !named, colored(e.me ? mine : speakerColor(e.speaker)));
        first = false;
        appendPost(mSceneLog, sep + e.text, e.me ? lerp(mine, LLColor4::white, 0.25f) : postColor(e.speaker), !e.me);
    }
    if (first)
    {
        mSceneLog->appendText(rp.rpActive() ? "Waiting for posts nearby." : "RP is off in this region. Type /rp in chat to start following the scene.",
                         false, colored(dim));
    }
    mSceneLog->setCursorAndScrollToEnd();

    if (mSceneInfo)
    {
        const std::set<std::string> active = rp.activeParticipants(LLDate::now().secondsSinceEpoch());
        std::string line = active.empty() ? std::string("No one else has posted lately.") : "In scene: " + joinNames(active);
        if (rp.hasPosted() && !rp.postedSince().empty()) line += "  |  Since you: " + joinNames(rp.postedSince());
        // a mention of your character (or your turn) shows here until dismissed in RP Assist
        const FSRPAssist::Alert& alert = rp.alert();
        if (alert.id)
        {
            line = "\xE2\x98\x85 " + alert.reason + " (" + alert.time + ")";
            mSceneInfo->setColor(LLColor4(1.f, 0.86f, 0.15f, 1.f));
        }
        else
        {
            mSceneInfo->setColor(LLUIColorTable::instance().getColor("LabelTextColor"));
        }
        mSceneInfo->setText(line);
    }
}

// ---------------------------------------------------------------------------- draft

void FSFloaterRPPop::refreshDraft()
{
    if (!mOptions || !mPost) return;
    const FSRPAssist& rp = FSRPAssist::instance();
    const std::vector<FSRPAssist::DisplayItem>& display = rp.display();
    mOptions->removeall();
    mOptionIndex.clear();
    S32 first_new = -1;
    for (size_t d = 0; d < display.size(); ++d)
    {
        const FSRPAssist::DisplayItem& item = display[d];
        if (item.user) continue;
        for (size_t k = 0; k < item.options.size(); ++k)
        {
            if (d >= mShownDisplayCount && first_new < 0) first_new = (S32)mOptionIndex.size();
            mOptions->add(llformat("%d. ", (S32)k + 1) + item.options[k].label, LLSD((S32)mOptionIndex.size()));
            mOptionIndex.emplace_back((S32)d, (S32)k);
        }
    }
    if (mOptionIndex.empty())
    {
        mOptions->add(rp.busy() ? "Drafting..." : "No options yet: add notes and click Draft", LLSD(-1));
        mOptions->selectFirstItem();
        if (display.empty()) mPost->clear();
    }
    else if (first_new >= 0)
    {
        mOptions->selectByValue(LLSD(first_new));       // a new round arrived: show its first option
        onOptionSelect();
    }
    mShownDisplayCount = display.size();
    FSMeltonianTips::markAI(this, { "pop_notes", "pop_draft_btn" }, rp.hasApiKey());
    if (rp.hasApiKey()) getChild<LLButton>("pop_draft_btn")->setEnabled(!rp.busy());
    updatePostLength();
    refreshStatus();
}

void FSFloaterRPPop::onOptionSelect()
{
    const S32 row = mOptions->getValue().asInteger();
    if (row < 0 || row >= (S32)mOptionIndex.size()) return;
    const auto [d, k] = mOptionIndex[row];
    const std::vector<FSRPAssist::DisplayItem>& display = FSRPAssist::instance().display();
    if (d < 0 || d >= (S32)display.size() || k < 0 || k >= (S32)display[d].options.size()) return;
    mPost->setText(display[d].options[k].text);
    updatePostLength();
}

void FSFloaterRPPop::updatePostLength()
{
    if (!mPostLen || !mPost) return;
    std::string text = mPost->getText();
    for (char& c : text)
    {
        if (c == '\n' || c == '\r') c = ' ';
    }
    if (text.find_first_not_of(' ') == std::string::npos)
    {
        mPostLen->setText(LLStringUtil::null);
        return;
    }
    if (gSavedSettings.getString("RPAssistPostVia") != "avatar")
    {
        text = llformat("/%d ", llmax(1, gSavedSettings.getS32("RPAssistEmoteChannel"))) + text;
    }
    S32 bytes = 0, parts = 0, limit = 1023;
    FSRPAssist::lengthInfo(text, bytes, parts, limit);
    mPostLen->setText(parts > 1 ? llformat("%d bytes, %d lines", bytes, parts) : llformat("%d bytes", bytes));
    mPostLen->setColor(parts > 1 ? LLColor4(1.f, 0.72f, 0.3f, 1.f) : LLColor4(0.65f, 0.75f, 0.8f, 1.f));
}

void FSFloaterRPPop::refreshStatus()
{
    if (!mDraftInfo) return;
    const FSRPAssist& rp = FSRPAssist::instance();
    std::string s = rp.status();
    if (s.empty() && !rp.hasApiKey()) s = "\xE2\x9C\xA6 Draft needs an AI service (RP Assist, Settings). Typing your own post works without it.";
    mDraftInfo->setText(s);
}

// ---------------------------------------------------------------------------- highlights

void FSFloaterRPPop::refreshHighlights()
{
    if (!mHlLog) return;
    const FSRPAssist& rp = FSRPAssist::instance();
    mHlLog->clear();
    const LLColor4 dim(0.6f, 0.6f, 0.6f, 1.f);
    const LLColor4 star(1.0f, 0.85f, 0.35f, 1.f);
    const LLColor4 text_col(0.92f, 0.92f, 0.92f, 1.f);
    bool first = true;
    S32 shown = 0;
    // oldest first, newest at the bottom, like chat
    std::vector<const FSRPAssist::Highlight*> recent;
    for (auto it = rp.highlights().rbegin(); it != rp.highlights().rend() && shown < 15; ++it, ++shown) recent.push_back(&*it);
    for (auto it = recent.rbegin(); it != recent.rend(); ++it)
    {
        const FSRPAssist::Highlight& h = **it;
        mHlLog->appendText(h.speaker, !first, colored(speakerColor(h.speaker)));
        first = false;
        if (h.for_you) mHlLog->appendText("  * you", false, colored(star));
        for (const std::string& b : h.bullets) mHlLog->appendText(" - " + b, true, colored(text_col));
    }
    if (first)
    {
        mHlLog->appendText(rp.watchList().empty() ? "Watch people on RP Assist's Highlights tab and their posts are summarised here."
                                                : "Nothing yet.", false, colored(dim));
    }
    if (rp.highlightsBusy()) mHlLog->appendText("Summarising...", true, colored(dim));
    mHlLog->setCursorAndScrollToEnd();
}
