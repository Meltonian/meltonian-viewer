/**
 * @file fsfloaterrpassist.cpp
 * @brief The RP Assist window (see fsfloaterrpassist.h, fsrpassist.h).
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
#include "fsfloaterrpassist.h"
#include "fsfloaterrppop.h"

#include "fsrpapplication.h"
#include "fsrpassist.h"
#include "fsrplooks.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llclipboard.h"
#include "llcombobox.h"
#include "lldir.h"
#include "lldate.h"
#include "llfilepicker.h"
#include "llfloaterreg.h"
#include "lllayoutstack.h"
#include "lllineeditor.h"
#include "llnotificationsutil.h"
#include "llscrollcontainer.h"
#include "llscrolllistctrl.h"
#include "llscrolllistitem.h"
#include "llspinctrl.h"
#include "llstyle.h"
#include "lltabcontainer.h"
#include "llviewercontrol.h"
#include "lltextbox.h"
#include "lltexteditor.h"
#include "llviewermenufile.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "llweb.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <stdexcept>

namespace
{
    class RPAssistFilePicker : public LLFilePickerThread
    {
    public:
        RPAssistFilePicker(LLHandle<LLFloater> handle, FSFloaterRPAssist::EPick what, bool multiple,
                           LLFilePicker::ELoadFilter filter = LLFilePicker::FFLOAD_ALL)
            : LLFilePickerThread(filter, multiple), mHandle(handle), mWhat(what) {}
        RPAssistFilePicker(LLHandle<LLFloater> handle, const std::string& proposed_name)
            : LLFilePickerThread(LLFilePicker::FFSAVE_ALL, proposed_name), mHandle(handle), mWhat(FSFloaterRPAssist::PICK_EXPORT) {}

        void notify(const std::vector<std::string>& filenames) override
        {
            if (filenames.empty()) return;
            if (auto* floater = static_cast<FSFloaterRPAssist*>(mHandle.get()))
            {
                floater->onFilesPicked(mWhat, filenames);
            }
        }

    private:
        LLHandle<LLFloater>       mHandle;
        FSFloaterRPAssist::EPick  mWhat;
    };

    void copyText(const std::string& text)
    {
        const LLWString w = utf8str_to_wstring(text);
        LLClipboard::instance().copyToClipboard(w, 0, (S32)w.size());
    }

    // Open a file or folder with the system's own program (Explorer, Word, the image viewer).
    void openWithSystem(const std::string& path)
    {
        if (gViewerWindow && gViewerWindow->getWindow()) gViewerWindow->getWindow()->openFile(path);
    }

    std::string localDate(F64 secs)
    {
        if (secs <= 0.0) return std::string();
        time_t t = (time_t)secs;
        struct tm tmv;
#if LL_WINDOWS
        localtime_s(&tmv, &t);
#else
        localtime_r(&t, &tmv);
#endif
        char buf[32];
        strftime(buf, sizeof(buf), "%Y-%m-%d", &tmv);
        return buf;
    }

    const FSRPApp::Field* findField(const FSRPApp::Template& t, const std::string& key)
    {
        for (const FSRPApp::Field& f : t.fields)
        {
            if (f.key == key) return &f;
        }
        return nullptr;
    }

    // A colour per speaker (or plain text when colours are off in the window).
    LLColor4 speakerColor(const std::string& name)
    {
        static LLCachedControl<bool> colors(gSavedSettings, "RPAssistSpeakerColors", true);
        return colors ? FSRPAssist::speakerColor(name) : LLColor4(0.92f, 0.92f, 0.92f, 1.f);
    }

    LLStyle::Params colored(const LLColor4& c)
    {
        LLStyle::Params p;
        p.color(c);
        p.readonly_color(c);    // read-only logs draw in this one
        return p;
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

    std::string listToLines(const LLSD& a)
    {
        std::string out;
        if (a.isArray())
        {
            for (const auto& v : llsd::inArray(a)) out += (out.empty() ? "" : "\n") + v.asString();
        }
        return out;
    }

    std::string listToCsv(const LLSD& a)
    {
        std::string out;
        if (a.isArray())
        {
            for (const auto& v : llsd::inArray(a)) out += (out.empty() ? "" : ", ") + v.asString();
        }
        return out;
    }
}

FSFloaterRPAssist::FSFloaterRPAssist(const LLSD& key) : LLFloater(key)
{
}

// the outfit picked on the Looks tab
struct FSRPLooksPick
{
    FSRPLooks::Look look;
};

FSFloaterRPAssist::~FSFloaterRPAssist()
{
    mEngineConnection.disconnect();
    mLooksConnection.disconnect();
}

// The window's contents are laid out for 660 x 560. Larger, they stretch to fill it; smaller
// (a short laptop screen), they keep that size and the window scrolls instead of squashing them.
static const S32 RP_CONTENT_MIN_WIDTH  = 640;
static const S32 RP_CONTENT_MIN_HEIGHT = 560;
static const S32 BUILDER_FIELDS_HEIGHT = 836;   // builder_fields in floater_fs_rpassist.xml

void FSFloaterRPAssist::reshape(S32 width, S32 height, bool called_from_parent)
{
    LLFloater::reshape(width, height, called_from_parent);
    fitContent();
    fitBuilderFields();
}

void FSFloaterRPAssist::fitContent()
{
    if (!mContentScroll || !mContentPanel) return;
    const LLRect view = mContentScroll->getRect();
    const S32 h = llmax(RP_CONTENT_MIN_HEIGHT, view.getHeight());
    // leave room for the scrollbar when the contents are taller than the window
    static LLUICachedControl<S32> scrollbar_size("UIScrollbarSize", 0);
    const S32 scrollbar = h > view.getHeight() ? (S32)scrollbar_size + 2 : 0;
    const S32 w = llmax(RP_CONTENT_MIN_WIDTH, view.getWidth() - scrollbar);
    if (mContentPanel->getRect().getWidth() != w || mContentPanel->getRect().getHeight() != h)
    {
        mContentPanel->reshape(w, h);       // the scroll container places it and sizes its scrollbar
    }
}

// The Builder's field list always scrolls: it is kept taller than its box, however big the window.
void FSFloaterRPAssist::fitBuilderFields()
{
    LLScrollContainer* box = findChild<LLScrollContainer>("builder_scroll");
    LLPanel* fields = findChild<LLPanel>("builder_fields");
    if (!box || !fields) return;
    const S32 need = llmax(BUILDER_FIELDS_HEIGHT, box->getRect().getHeight() + 40);
    if (fields->getRect().getHeight() != need) fields->reshape(fields->getRect().getWidth(), need);
}

// Keep the whole window on screen, above the bottom toolbar: a window running off the bottom
// hides its lower fields and its own resize edge.
void FSFloaterRPAssist::keepOnScreen()
{
    if (!gFloaterView || isMinimized() || getHost() || getParent() != gFloaterView) return;
    const LLRect snap = gFloaterView->getSnapRect();
    LLRect r = getRect();
    if (r.getHeight() > snap.getHeight() && snap.getHeight() >= getMinHeight())
    {
        LLRect nr;
        nr.setLeftTopAndSize(r.mLeft, r.mTop, r.getWidth(), snap.getHeight());
        setShape(nr);
        r = getRect();
    }
    S32 dy = 0;
    if (r.mBottom < snap.mBottom) dy = snap.mBottom - r.mBottom;
    if (r.mTop + dy > snap.mTop) dy = snap.mTop - r.mTop;
    if (dy != 0) translate(0, dy);
}

void FSFloaterRPAssist::draw()
{
    keepOnScreen();
    LLFloater::draw();
}

bool FSFloaterRPAssist::postBuild()
{
    FSRPAssist& rp = FSRPAssist::instance();

    mContentScroll    = getChild<LLScrollContainer>("rp_scroll");
    mContentPanel     = getChild<LLPanel>("rp_content");
    fitContent();
    fitBuilderFields();

    mCharacterCombo   = getChild<LLComboBox>("character_combo");
    mRegionText       = getChild<LLTextBox>("region_text");
    mTestModeCheck    = getChild<LLCheckBoxCtrl>("test_mode_check");
    mRpHereCheck      = getChild<LLCheckBoxCtrl>("rp_here_check");
    mAlertPanel       = getChild<LLPanel>("alert_panel");
    mAlertText        = getChild<LLTextBox>("alert_text");
    mStatusText       = getChild<LLTextBox>("status_text");
    mSceneLog         = getChild<LLTextEditor>("scene_log");
    mParticipantsText = getChild<LLTextBox>("participants_text");
    mTestPanel        = getChild<LLLayoutPanel>("test_panel");
    mOptionsList      = getChild<LLScrollListCtrl>("options_list");
    mPostEditor       = getChild<LLTextEditor>("post_editor");
    mRosterList       = getChild<LLScrollListCtrl>("roster_list");
    mPostLen          = getChild<LLTextBox>("post_len");
    mLooksList        = getChild<LLScrollListCtrl>("looks_list");
    mSendMode         = getChild<LLComboBox>("send_mode");
    mHighlightsLog    = getChild<LLTextEditor>("highlights_log");
    mRecapCombo       = getChild<LLComboBox>("recap_combo");
    mProfileList      = getChild<LLScrollListCtrl>("profile_list");
    mSourceList       = getChild<LLScrollListCtrl>("source_list");
    mSourceText       = getChild<LLTextEditor>("src_text");
    mApiKeyStatus     = getChild<LLTextBox>("api_key_status");

    // top bar
    mCharacterCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onCharacterSelect(); });
    mTestModeCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { FSRPAssist::instance().setTestMode(mTestModeCheck->get()); });
    mRpHereCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { FSRPAssist::instance().setRpHere(mRpHereCheck->get()); });
    getChild<LLButton>("new_scene_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { FSRPAssist::instance().newScene(); });
    getChild<LLButton>("alert_dismiss_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { FSRPAssist::instance().ackAlert(); });
    getChild<LLCheckBoxCtrl>("scene_colors_check")->setCommitCallback([this](LLUICtrl*, const LLSD&) { refreshScene(); refreshHighlights(); });
    getChild<LLButton>("export_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        const std::string region = FSRPAssist::instance().region();
        time_t t = time(nullptr);
        tm local{};
#if LL_WINDOWS
        localtime_s(&local, &t);
#else
        localtime_r(&t, &local);
#endif
        char stamp[32];
        strftime(stamp, sizeof(stamp), "%Y-%m-%d %H%M", &local);
        std::string name = "RP scene " + (region.empty() ? std::string("log") : region) + " " + stamp + ".txt";
        for (char& c : name)
        {
            if (std::string("\\/:*?\"<>|").find(c) != std::string::npos) c = '-';
        }
        (new RPAssistFilePicker(getHandle(), name))->getFile();
    });

    // scene / test
    getChild<LLButton>("test_post_them")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTestPost(false); });
    getChild<LLButton>("test_post_me")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTestPost(true); });
    getChild<LLButton>("test_reply_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPartnerReply(); });

    // drafting
    LLComboBox* draft_length = getChild<LLComboBox>("draft_length");
    LLComboBox* test_length = getChild<LLComboBox>("test_length");
    LLComboBox* f_length = getChild<LLComboBox>("f_default_length");
    // the AI mark on the choices of the AI-only lists
    const std::string ai_mark = "\xE2\x9C\xA6 ";
    draft_length->add(ai_mark + "Default", LLSD(""));
    test_length->add(ai_mark + "Default", LLSD(""));
    for (const std::string& l : FSRPAssist::lengthNames())
    {
        draft_length->add(ai_mark + l, LLSD(l));
        test_length->add(ai_mark + l, LLSD(l));
        f_length->add(l, LLSD(l));
    }
    draft_length->selectFirstItem();
    test_length->selectFirstItem();
    LLComboBox* test_count = getChild<LLComboBox>("test_count");
    for (S32 i = 1; i <= 4; ++i) test_count->add(llformat("%d", i), LLSD(i));
    test_count->selectFirstItem();

    getChild<LLButton>("draft_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onDraft(); });
    getChild<LLButton>("clear_drafts_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { FSRPAssist::instance().clearDrafts(); });
    getChild<LLButton>("refine_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRefine(); });
    getChild<LLLineEditor>("refine_input")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRefine(); });
    getChild<LLLineEditor>("refine_input")->setCommitOnFocusLost(false);
    mOptionsList->setCommitOnSelectionChange(true);
    mOptionsList->setCommitCallback([this](LLUICtrl*, const LLSD&) { onOptionSelect(); });
    getChild<LLButton>("send_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSendInWorld(); });
    getChild<LLButton>("post_test_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPostTest(); });
    getChild<LLButton>("copy_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onCopyPost(); });
    getChild<LLButton>("check_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onCheckContinuity(); });
    mPostEditor->setKeystrokeCallback([this](LLTextEditor*) { updatePostLength(); });

    // highlights
    getChild<LLButton>("watch_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        FSRPAssist::instance().setWatchList(getChild<LLLineEditor>("watch_input")->getText());
        setLocalStatus("Watching: " + getChild<LLLineEditor>("watch_input")->getText());
    });
    getChild<LLButton>("recap_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        FSRPAssist::instance().recap(mRecapCombo->getValue().asString());
    });
    getChild<LLButton>("hl_clear_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { FSRPAssist::instance().clearHighlights(); });

    // characters
    mProfileList->setCommitOnSelectionChange(true);
    mProfileList->setCommitCallback([this](LLUICtrl*, const LLSD&) { onProfileSelect(); });
    getChild<LLButton>("prof_new_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onProfileNew(); });
    getChild<LLButton>("prof_save_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onProfileSave(); });
    getChild<LLButton>("prof_delete_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onProfileDelete(); });
    getChild<LLButton>("prof_import_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onProfileImport(); });
    getChild<LLButton>("prof_test_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        LLSD p = FSRPAssist::instance().createTestCharacter(getChild<LLLineEditor>("f_character_name")->getText().empty() || !mEditPid.empty()
                                                            ? std::string() : getChild<LLLineEditor>("f_character_name")->getText());
        if (!p.isMap())
        {
            setLocalStatus("Wait until you've arrived in a region, then try again.");
            return;
        }
        mEditPid = p["id"].asString();
        refreshProfiles();
        loadProfileFields(p);
        refreshSources();
        setLocalStatus("Test character " + p["character_name"].asString() + " is active here, with RP on. Edit it like any character; delete it when done.");
    });

    // sources
    getChild<LLButton>("src_view_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourceView(); });
    getChild<LLButton>("src_refresh_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourceRefresh(); });
    getChild<LLButton>("src_remove_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourceRemove(); });
    getChild<LLButton>("src_add_url_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourceAddUrl(); });
    getChild<LLButton>("src_add_paste_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourceAddPaste(); });
    getChild<LLButton>("src_add_file_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourceAddFile(); });
    getChild<LLButton>("src_save_text_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourceSaveText(); });

    // character builder
    getChild<LLComboBox>("builder_select")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderSelect(); });
    getChild<LLButton>("builder_new_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        mBuilderPid.clear();
        mBuilderUndo = LLSD();
        mPendingAIFields.clear();
        loadSheet(LLSD::emptyMap());
        getChild<LLComboBox>("builder_select")->selectByValue(LLSD(""));
        setLocalStatus("New character: write as much or as little as you like, then Develop with Claude.");
    });
    getChild<LLButton>("builder_develop_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderDevelop(); });
    getChild<LLLineEditor>("builder_ask")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderDevelop(); });
    getChild<LLLineEditor>("builder_ask")->setCommitOnFocusLost(false);
    getChild<LLButton>("builder_undo_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderUndo(); });
    getChild<LLButton>("builder_save_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderSave(false); });
    getChild<LLButton>("builder_use_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderSave(true); });
    getChild<LLButton>("builder_export_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderExport(); });
    getChild<LLButton>("builder_gdocs_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuilderGoogleDocs(); });
    getChild<LLButton>("builder_opendoc_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        const std::string url = FSRPAssist::instance().getProfile(mBuilderPid)["doc_url"].asString();
        if (!url.empty()) LLWeb::loadURLExternal(url);
    });

    // small pop-out windows to keep beside the world view
    for (const auto& [btn, tab] : { std::pair<const char*, const char*>{ "scene_pop_btn", "scene" },
                                    { "draft_pop_btn", "draft" }, { "hl_pop_btn", "highlights" } })
    {
        const std::string which = tab;
        getChild<LLButton>(btn)->setCommitCallback([which](LLUICtrl*, const LLSD&)
        {
            if (auto* pop = LLFloaterReg::showTypedInstance<FSFloaterRPPop>("fs_rp_pop", LLSD(which), true)) pop->selectTab(which);
        });
    }

    // character application
    getChild<LLComboBox>("app_select")->setCommitCallback([this](LLUICtrl* ctrl, const LLSD&)
    {
        mAppPid = ctrl->getValue().asString();
        mAppFieldKey.clear();
        refreshApplication();
    });
    getChild<LLComboBox>("app_status")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppStatus(); });
    getChild<LLCheckBoxCtrl>("app_no_approval")->setCommitCallback([this](LLUICtrl* ctrl, const LLSD&)
    {
        if (mAppPid.empty()) return;
        LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
        app["no_approval"] = ctrl->getValue().asBoolean();
        FSRPAssist::instance().saveApplication(mAppPid, app);
        refreshApplication();
    });
    getChild<LLComboBox>("app_template")->setCommitCallback([this](LLUICtrl* ctrl, const LLSD&)
    {
        if (mAppPid.empty()) return;
        LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
        app["template"] = ctrl->getValue().asString();
        FSRPAssist::instance().saveApplication(mAppPid, app);
        mAppFieldKey.clear();
        refreshApplication();
        loadAppField();
    });
    getChild<LLButton>("app_templates_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { openWithSystem(FSRPApp::templatesDir()); });
    getChild<LLButton>("app_rules_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { openUrlFromTemplate(true); });
    getChild<LLButton>("app_apply_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { openUrlFromTemplate(false); });
    getChild<LLScrollListCtrl>("app_checklist")->setCommitCallback([this](LLUICtrl* ctrl, const LLSD&)
    {
        LLScrollListItem* item = static_cast<LLScrollListCtrl*>(ctrl)->getFirstSelected();
        mAppFieldKey = item ? item->getValue().asString() : std::string();
        loadAppField();
    });
    getChild<LLScrollListCtrl>("app_images")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        const S32 i = selectedImage();
        const LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
        getChild<LLLineEditor>("app_img_caption")->setText(i >= 0 ? app["images"][i]["caption"].asString() : std::string());
    });
    getChild<LLScrollListCtrl>("app_images")->setDoubleClickCallback([this]()
    {
        const S32 i = selectedImage();
        if (i < 0) return;
        const LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
        openWithSystem(gDirUtilp->add(FSRPAssist::instance().characterImageDir(mAppPid), app["images"][i]["file"].asString()));
    });
    getChild<LLButton>("app_img_add")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        if (mAppPid.empty())
        {
            setLocalStatus("Pick a character first.");
            return;
        }
        (new RPAssistFilePicker(getHandle(), PICK_APP_IMAGES, true, LLFilePicker::FFLOAD_IMAGE))->getFile();
    });
    getChild<LLButton>("app_img_up")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppImageUp(); });
    getChild<LLButton>("app_img_remove")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppImageRemove(); });
    getChild<LLButton>("app_img_view")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        const S32 i = selectedImage();
        if (i < 0)
        {
            setLocalStatus("Select a picture first.");
            return;
        }
        const LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
        openWithSystem(gDirUtilp->add(FSRPAssist::instance().characterImageDir(mAppPid), app["images"][i]["file"].asString()));
    });
    getChild<LLLineEditor>("app_img_caption")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppCaption(); });
    getChild<LLLineEditor>("app_img_caption")->setCommitOnFocusLost(false);
    getChild<LLButton>("app_field_save")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppFieldSave(); });
    getChild<LLButton>("app_field_copy")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        copyText(getChild<LLTextEditor>("app_field_text")->getText());
        setLocalStatus("Answer copied.");
    });
    getChild<LLButton>("app_text_copy")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        if (mAppPid.empty()) return;
        FSRPAssist& rp = FSRPAssist::instance();
        const LLSD app = rp.applicationFor(mAppPid);
        copyText(FSRPApp::plainText(FSRPApp::loadTemplate(app["template"].asString()), rp.sheetFor(mAppPid), app));
        setLocalStatus("Whole application copied as text.");
    });
    getChild<LLButton>("app_discord_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppDiscord(); });
    getChild<LLButton>("app_docx_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppDocx(); });
    getChild<LLButton>("app_submit_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppSubmit(); });
    getChild<LLButton>("app_notes_save")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppNotesSave(); });
    getChild<LLButton>("app_activate_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAppActivate(); });
    getChild<LLButton>("app_open_folder")->setCommitCallback([](LLUICtrl*, const LLSD&)
    {
        const std::string dir = gDirUtilp->add(FSRPAssist::instance().dataDir(), "characters");
        LLFile::mkdir(dir);
        openWithSystem(dir);
    });

    // looks
    getChild<LLTabContainer>("rp_tabs")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        if (getChild<LLTabContainer>("rp_tabs")->getCurrentPanel() == getChild<LLPanel>("looks_tab")) refreshLooks();
        if (appTabVisible()) refreshApplication();
        fitBuilderFields();
    });
    getChild<LLCheckBoxCtrl>("looks_all")->setCommitCallback([this](LLUICtrl*, const LLSD&) { refreshLooks(); });
    getChild<LLButton>("look_organizer_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { LLFloaterReg::showInstance("fs_outfits"); });
    getChild<LLButton>("look_save_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        const LLSD p = FSRPAssist::instance().currentProfile();
        if (!p.isMap()) return;
        LLSD prefs;
        prefs["outfit_tag"] = getChild<LLLineEditor>("look_tag")->getText();
        prefs["outfit_name"] = getChild<LLLineEditor>("look_name")->getText();
        FSRPAssist::instance().setLookPrefs(p["id"].asString(), prefs);
        mLooksPid.clear();      // reload the fields from the saved character
        refreshLooks();
        setLocalStatus("Saved the outfit naming for " + p["character_name"].asString() + ".");
    });
    getChild<LLButton>("look_wear_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        FSRPLooksPick pick;
        if (selectedLook(pick)) FSRPAssist::instance().wearLook(pick.look.id.asString(), false);
    });
    getChild<LLButton>("look_add_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        FSRPLooksPick pick;
        if (selectedLook(pick)) FSRPAssist::instance().wearLook(pick.look.id.asString(), true);
    });
    getChild<LLButton>("look_off_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        FSRPLooksPick pick;
        if (selectedLook(pick)) FSRPLooks::instance().takeOff(pick.look);
    });
    getChild<LLButton>("look_default_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        FSRPLooksPick pick;
        const LLSD p = FSRPAssist::instance().currentProfile();
        if (!p.isMap() || !selectedLook(pick)) return;
        if (pick.look.addon)
        {
            setLocalStatus("Add-ons can't be a default look; pick a full look.");
            return;
        }
        LLSD prefs;
        prefs["default_look"] = pick.look.folder;
        FSRPAssist::instance().setLookPrefs(p["id"].asString(), prefs);
        refreshLooks();
        setLocalStatus(pick.look.label + " is now the default look for " + p["character_name"].asString() + ".");
    });
    mLooksList->setDoubleClickCallback([this]()
    {
        FSRPLooksPick pick;
        if (selectedLook(pick)) FSRPAssist::instance().wearLook(pick.look.id.asString(), false);
    });
    mLooksConnection = FSRPLooks::instance().setChangedCallback([this]()
    {
        if (!FSRPLooks::instance().status().empty()) mLocalStatus = FSRPLooks::instance().status();
        if (getChild<LLTabContainer>("rp_tabs")->getCurrentPanel() == getChild<LLPanel>("looks_tab")) refreshLooks();
        refreshStatus();
    });

    // settings
    getChild<LLButton>("api_key_save_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onApiKeySave(); });
    getChild<LLButton>("api_key_clear_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onApiKeyClear(); });
    getChild<LLButton>("api_key_test_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onApiKeyTest(); });
    getChild<LLComboBox>("provider_combo")->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        mLocalStatus.clear();
        refreshSettings();
        refreshStatus();
    });
    {
        LLLineEditor* model = getChild<LLLineEditor>("model_input");
        model->setCommitOnFocusLost(true);
        model->setCommitCallback([](LLUICtrl* ctrl, const LLSD&)
        {
            std::string m = ctrl->getValue().asString();
            LLStringUtil::trim(m);
            gSavedSettings.setString(FSRPAssist::modelSettingFor(FSRPAssist::provider()), m);
        });
    }

    getChild<LLLineEditor>("watch_input")->setText(
        [&rp]() { std::string s; for (const auto& w : rp.watchList()) s += (s.empty() ? "" : ", ") + w; return s; }());

    FSMeltonianTips::setTabToolTips(getChild<LLTabContainer>("rp_tabs"), {
        { "scene_tab",       "The scene: everyone's in-character posts nearby, who's in it and whose turn is next." },
        { "draft_tab",       "Write your next post: type it yourself, or \xE2\x9C\xA6 draft options with AI, then send it in world." },
        { "highlights_tab",  "\xE2\x9C\xA6 Short AI summaries of the posts of the people you choose to watch." },
        { "characters_tab",  "Your characters: names, aliases, regions, posting style, notes and titler lines." },
        { "looks_tab",       "Each character's outfits: wear a look or an add-on, and choose the default look." },
        { "builder_tab",     "Write a full character sheet, by hand or with \xE2\x9C\xA6 optional AI help." },
        { "application_tab", "A sim's character application: checklist, pictures, Word or Discord copies, and approval." },
        { "sources_tab",     "Lore for each character's sims (web pages, files, pasted text), used by the AI features." },
        { "settings_tab",    "AI service and key, how posts are sent, chat options, tooltips and where files are kept." } });

    mEngineConnection = rp.setChangedCallback([this](U32 what) { onEngineChanged(what); });
    refreshAll();
    return true;
}

void FSFloaterRPAssist::onOpen(const LLSD& key)
{
    FSRPAssist::instance().init();
    refreshAll();
}

void FSFloaterRPAssist::onEngineChanged(U32 what)
{
    if (what & (FSRPAssist::CHANGED_SCENE | FSRPAssist::CHANGED_PROFILES)) refreshTop();
    if (what & FSRPAssist::CHANGED_SCENE) refreshScene();
    if (what & (FSRPAssist::CHANGED_SCENE | FSRPAssist::CHANGED_ROSTER | FSRPAssist::CHANGED_PROFILES)) refreshRoster();
    if (what & FSRPAssist::CHANGED_ALERT)
    {
        refreshAlert();
        // your turn: show the Draft tab
        const S32 id = FSRPAssist::instance().alert().id;
        if (id && id != mLastAlertShown && gSavedSettings.getBOOL("RPAssistOpenOnAlert"))
        {
            getChild<LLTabContainer>("rp_tabs")->selectTabByName("draft_tab");
        }
        if (id) mLastAlertShown = id;
    }
    if (what & FSRPAssist::CHANGED_DRAFT) refreshDraft();
    if (what & FSRPAssist::CHANGED_HIGHLIGHTS) refreshHighlights();
    if (what & FSRPAssist::CHANGED_PROFILES) refreshLooks();
    if (what & FSRPAssist::CHANGED_PROFILES)
    {
        refreshProfiles();
        refreshSources();
        refreshBuilderLists();
        if (appTabVisible()) refreshApplication();
    }
    if (what & FSRPAssist::CHANGED_STATUS)
    {
        refreshSettings();
        refreshTop();
    }
    refreshStatus();
}

void FSFloaterRPAssist::refreshAll()
{
    refreshTop();
    refreshScene();
    refreshRoster();
    refreshAlert();
    refreshDraft();
    refreshHighlights();
    refreshProfiles();
    refreshSources();
    refreshSettings();
    refreshBuilderLists();
    refreshApplication();
    refreshStatus();
}

void FSFloaterRPAssist::setLocalStatus(const std::string& text)
{
    mLocalStatus = text;
    refreshStatus();
}

void FSFloaterRPAssist::refreshStatus()
{
    const FSRPAssist& rp = FSRPAssist::instance();
    std::string s = rp.status();
    if (s.empty()) s = mLocalStatus;
    if (s.empty() && !rp.hasApiKey()) s = "\xE2\x9C\xA6 marks AI features: set up an AI service on the Settings tab to use them. Everything else works without it.";
    mStatusText->setText(s);
}

// ---------------------------------------------------------------------------- top bar

void FSFloaterRPAssist::refreshTop()
{
    const FSRPAssist& rp = FSRPAssist::instance();
    const LLSD current = rp.currentProfile();
    const std::string current_label = current.isMap() ? current["label"].asString() : "none";

    mCharacterCombo->removeall();
    mCharacterCombo->add("Auto by region (" + current_label + ")", LLSD(""));
    for (const LLSD& p : rp.listProfiles())
    {
        mCharacterCombo->add(p["label"].asString(), LLSD(p["id"].asString()));
    }
    mCharacterCombo->selectByValue(LLSD(rp.manualProfileId()));

    mRegionText->setText(rp.region().empty() ? std::string("Region: ?") : "Region: " + rp.region());
    mTestModeCheck->set(rp.testMode());
    mRpHereCheck->set(rp.rpActive());
    mRpHereCheck->setEnabled(!rp.region().empty());
    mTestPanel->setVisible(rp.testMode());
}

void FSFloaterRPAssist::onCharacterSelect()
{
    FSRPAssist::instance().selectProfile(mCharacterCombo->getValue().asString());
}

// ---------------------------------------------------------------------------- scene

void FSFloaterRPAssist::refreshScene()
{
    const FSRPAssist& rp = FSRPAssist::instance();
    mSceneLog->clear();
    const LLColor4 dim(0.6f, 0.6f, 0.6f, 1.f);
    const LLColor4 mine(0.55f, 0.75f, 1.0f, 1.f);
    const LLColor4 text_col(0.92f, 0.92f, 0.92f, 1.f);
    std::vector<const FSRPAssist::Entry*> entries = rp.windowEntries();
    const size_t start = entries.size() > 300 ? entries.size() - 300 : 0;
    bool first = true;
    std::set<std::string> speakers;
    for (size_t i = start; i < entries.size(); ++i)
    {
        const FSRPAssist::Entry& e = *entries[i];
        if (!e.me) speakers.insert(e.speaker);
        const std::string stamp = "[" + FSRPAssist::formatEntry(e).substr(1, 5) + "] ";
        mSceneLog->appendText(stamp, !first, colored(dim));
        first = false;
        if (e.ooc)
        {
            mSceneLog->appendText(FSRPAssist::formatEntry(e, false) + "  (OOC)", false, colored(dim));
            continue;
        }
        const std::string sep = !e.emote ? ": " : (e.text.rfind("'", 0) == 0 ? "" : " ");
        const bool named = !e.me && !rp.mentionSpans(e.text).empty();
        if (named) mSceneLog->appendText("\xE2\x98\x85 ", false, colored(LLColor4(1.f, 0.86f, 0.15f, 1.f)));   // a star: you're named here
        const std::string who = e.me ? "(you) " + e.speaker : e.speaker;
        mSceneLog->appendText(who, false, colored(e.me ? mine : speakerColor(e.speaker)));
        appendPost(mSceneLog, sep + e.text, e.me ? lerp(mine, LLColor4::white, 0.25f) : postColor(e.speaker), !e.me);
    }
    if (first)
    {
        mSceneLog->appendText(rp.rpActive()
            ? "Waiting for local chat. Posts within range show up here."
            : "RP is off in this region, so local chat isn't followed and there are no turn alerts. "
              "Tick \"RP here\" (or type /rp in chat) when a scene starts.", false, colored(dim));
    }
    mSceneLog->setCursorAndScrollToEnd();

    std::string line;
    const std::set<std::string> active = rp.activeParticipants(LLDate::now().secondsSinceEpoch());
    line = active.empty() ? std::string("No one else has posted in the last 20 minutes.") : "In scene: " + joinNames(active);
    if (rp.hasPosted())
    {
        line += rp.postedSince().empty() ? std::string("   |   No one has posted since you.")
                                         : "   |   Posted since you: " + joinNames(rp.postedSince());
    }
    mParticipantsText->setText(line);

    const std::string keep = mRecapCombo->getValue().asString();
    mRecapCombo->removeall();
    for (const auto& s : speakers) mRecapCombo->add(s, LLSD(s));
    if (!keep.empty()) mRecapCombo->selectByValue(LLSD(keep));
}

void FSFloaterRPAssist::refreshRoster()
{
    if (!mRosterList) return;
    const FSRPAssist& rp = FSRPAssist::instance();
    const F64 now = LLDate::now().secondsSinceEpoch();
    const std::vector<FSRPAssist::RosterRow> rows = rp.roster();
    mRosterList->deleteAllItems();
    if (rows.empty())
    {
        mRosterList->setCommentText(rp.rpActive() ? "No one has posted in this scene yet."
                                                  : "RP is off in this region. Tick \"RP here\" when a scene starts.");
        return;
    }
    const LLColor4 mine(0.55f, 0.75f, 1.0f, 1.f);
    const LLColor4 dim(0.6f, 0.6f, 0.6f, 1.f);
    const LLColor4 turn(1.0f, 0.85f, 0.35f, 1.f);
    for (const FSRPAssist::RosterRow& r : rows)
    {
        std::string last = "not yet";
        if (r.last_post > 0.0)
        {
            const S32 secs = (S32)llmax(0.0, now - r.last_post);
            last = secs < 60 ? std::string("just now")
                 : secs < 3600 ? llformat("%d min ago", secs / 60)
                 : llformat("%d h %d min ago", secs / 3600, (secs % 3600) / 60);
        }
        std::string since;
        if (r.me) since = r.next ? "your turn" : "";
        else if (rp.hasPosted()) since = r.posted_since ? "posted" : "not yet";

        LLSD row;
        row["columns"][0]["column"] = "next";
        row["columns"][0]["value"] = r.next ? "\xE2\x96\xB6" : "";
        row["columns"][1]["column"] = "name";
        row["columns"][1]["value"] = r.me ? r.name + " (you)" : r.name;
        row["columns"][2]["column"] = "last";
        row["columns"][2]["value"] = last;
        row["columns"][3]["column"] = "posts";
        row["columns"][3]["value"] = r.posts > 0 ? llformat("%d", r.posts) : std::string();
        row["columns"][4]["column"] = "since";
        row["columns"][4]["value"] = since;
        row["columns"][5]["column"] = "typing";
        row["columns"][5]["value"] = r.typing ? "typing..." : "";
        if (r.next)
        {
            for (S32 i = 0; i < 6; ++i) row["columns"][i]["font"]["style"] = "BOLD";
        }
        if (LLScrollListItem* item = mRosterList->addElement(row))
        {
            if (LLScrollListCell* cell = item->getColumn(0)) cell->setColor(turn);
            if (LLScrollListCell* cell = item->getColumn(1)) cell->setColor(r.me ? mine : speakerColor(r.name));
            if (LLScrollListCell* cell = item->getColumn(5)) cell->setColor(turn);
            if (!r.me && !r.posted_since && rp.hasPosted())
            {
                if (LLScrollListCell* cell = item->getColumn(4)) cell->setColor(dim);
            }
        }
    }
}

bool FSFloaterRPAssist::selectedLook(FSRPLooksPick& out) const
{
    LLScrollListItem* item = mLooksList ? mLooksList->getFirstSelected() : nullptr;
    if (!item)
    {
        const_cast<FSFloaterRPAssist*>(this)->setLocalStatus("Pick a look in the list first.");
        return false;
    }
    const std::string id = item->getValue().asString();
    bool loading = false;
    for (const FSRPLooks::Look& l : FSRPLooks::instance().allOutfits(loading))
    {
        if (l.id.asString() == id)
        {
            out.look = l;
            return true;
        }
    }
    return false;
}

void FSFloaterRPAssist::refreshLooks()
{
    if (!mLooksList) return;
    const FSRPAssist& rp = FSRPAssist::instance();
    const LLSD p = rp.currentProfile();
    const std::string pid = p.isMap() ? p["id"].asString() : "";
    if (pid != mLooksPid)
    {
        mLooksPid = pid;
        getChild<LLLineEditor>("look_tag")->setText(p.isMap() ? FSRPLooks::tagOf(p) : std::string());
        getChild<LLLineEditor>("look_name")->setText(p.isMap() ? p["outfit_name"].asString() : std::string());
    }
    const bool have = p.isMap();
    for (const char* n : { "look_tag", "look_name", "look_save_btn", "look_wear_btn", "look_add_btn", "look_off_btn", "look_default_btn" })
    {
        getChild<LLUICtrl>(n)->setEnabled(have);
    }

    const std::string tag = FSRPLooks::tagOf(p);
    getChild<LLTextBox>("looks_for")->setText(!have ? std::string("No character for this region. Pick one at the top to see its looks.")
        : "Looks for " + FSRPLooks::nameOf(p) + (tag.empty() ? std::string(" (no sim tag: untagged outfits only)") : " in [" + tag + "]"));

    const std::string selected = mLooksList->getFirstSelected() ? mLooksList->getFirstSelected()->getValue().asString() : "";
    mLooksList->deleteAllItems();
    bool loading = false;
    const std::vector<FSRPLooks::Look> looks = FSRPLooks::instance().looksFor(p, getChild<LLCheckBoxCtrl>("looks_all")->get(), loading);
    const std::string def = p.isMap() ? p["default_look"].asString() : "";
    for (const FSRPLooks::Look& l : looks)
    {
        LLSD row;
        row["value"] = l.id.asString();
        row["columns"][0]["column"] = "def";
        row["columns"][0]["value"] = (!def.empty() && l.folder == def) ? "\xE2\x98\x85" : "";
        row["columns"][1]["column"] = "kind";
        row["columns"][1]["value"] = l.addon ? "Add-on" : "Look";
        row["columns"][2]["column"] = "look";
        row["columns"][2]["value"] = l.addon ? "+ " + l.label : l.label;
        row["columns"][3]["column"] = "tag";
        row["columns"][3]["value"] = l.tag.empty() ? std::string("any sim") : "[" + l.tag + "]";
        mLooksList->addElement(row);
    }
    if (!selected.empty()) mLooksList->selectByValue(LLSD(selected));
    if (looks.empty())
    {
        mLooksList->setCommentText(loading ? "Outfits are still loading..."
            : have ? "No outfits named for " + FSRPLooks::nameOf(p) + " yet. Name them like [" + (tag.empty() ? std::string("Tag") : tag)
                     + "] " + FSRPLooks::nameOf(p) + " - Court in My Outfits."
                   : std::string());
    }
}

void FSFloaterRPAssist::refreshAlert()
{
    const FSRPAssist::Alert& a = FSRPAssist::instance().alert();
    mAlertPanel->setVisible(a.id != 0);
    if (a.id) mAlertText->setText("[" + a.time + "] " + a.reason);
}

void FSFloaterRPAssist::onTestPost(bool me)
{
    LLLineEditor* text = getChild<LLLineEditor>("test_text");
    FSRPAssist::instance().testAddLine(getChild<LLLineEditor>("test_speaker")->getText(), text->getText(), me,
                                       getChild<LLCheckBoxCtrl>("test_emote")->get());
    text->clear();
}

void FSFloaterRPAssist::onPartnerReply()
{
    FSRPAssist::instance().partnerReply(getChild<LLLineEditor>("test_partners")->getText(),
                                        getChild<LLLineEditor>("test_direction")->getText(),
                                        getChild<LLComboBox>("test_length")->getValue().asString(),
                                        getChild<LLComboBox>("test_count")->getValue().asInteger());
}

// ---------------------------------------------------------------------------- drafting

void FSFloaterRPAssist::refreshDraft()
{
    const std::vector<FSRPAssist::DisplayItem>& display = FSRPAssist::instance().display();
    mOptionsList->deleteAllItems();
    mOptionIndex.clear();
    S32 first_new_row = -1;
    for (size_t d = 0; d < display.size(); ++d)
    {
        const FSRPAssist::DisplayItem& item = display[d];
        if (item.user)
        {
            if (LLScrollListItem* row = mOptionsList->addSimpleElement("> " + item.text))
            {
                row->setEnabled(false);
            }
            mOptionIndex.emplace_back(-1, -1);
            continue;
        }
        for (size_t k = 0; k < item.options.size(); ++k)
        {
            if (d >= mShownDisplayCount && first_new_row < 0) first_new_row = (S32)mOptionIndex.size();
            mOptionsList->addSimpleElement(llformat("    %d. ", (S32)k + 1) + item.options[k].label);
            mOptionIndex.emplace_back((S32)d, (S32)k);
        }
    }
    if (display.empty())
    {
        mPostEditor->clear();
        updatePostLength();
    }
    else if (first_new_row >= 0)
    {
        // a new round of options arrived: show its first option
        mOptionsList->selectNthItem(first_new_row);
        mOptionsList->scrollToShowSelected();
        onOptionSelect();
    }
    mShownDisplayCount = display.size();
    const bool ai = FSRPAssist::instance().hasApiKey();
    getChild<LLButton>("draft_btn")->setEnabled(ai && !FSRPAssist::instance().busy());
    getChild<LLButton>("refine_btn")->setEnabled(ai && !FSRPAssist::instance().busy() && !display.empty());
}

void FSFloaterRPAssist::onOptionSelect()
{
    const S32 row = mOptionsList->getFirstSelectedIndex();
    if (row < 0 || row >= (S32)mOptionIndex.size()) return;
    const auto [d, k] = mOptionIndex[row];
    const std::vector<FSRPAssist::DisplayItem>& display = FSRPAssist::instance().display();
    if (d < 0 || d >= (S32)display.size() || k < 0 || k >= (S32)display[d].options.size()) return;
    mPostEditor->setText(display[d].options[k].text);
    updatePostLength();
}

void FSFloaterRPAssist::onDraft()
{
    setLocalStatus("");
    FSRPAssist::instance().draft(getChild<LLLineEditor>("draft_notes")->getText(),
                                 getChild<LLComboBox>("draft_length")->getValue().asString());
    refreshDraft();
}

void FSFloaterRPAssist::onRefine()
{
    LLLineEditor* input = getChild<LLLineEditor>("refine_input");
    const std::string text = input->getText();
    if (text.empty()) return;
    FSRPAssist::instance().refine(text);
    input->clear();
    refreshDraft();
}

void FSFloaterRPAssist::onSendInWorld()
{
    FSRPAssist::instance().sendInWorld(mPostEditor->getText(), mSendMode->getValue().asString());
}

void FSFloaterRPAssist::onPostTest()
{
    const std::string text = mPostEditor->getText();
    if (text.empty()) return;
    const std::string mode = mSendMode->getValue().asString();
    const bool emote = mode == "emote" || (mode != "say" && (std::islower((unsigned char)text[0]) || text[0] == '\''));
    FSRPAssist::instance().testAddLine("", text, true, emote);
}

void FSFloaterRPAssist::updatePostLength()
{
    if (!mPostLen) return;
    std::string text = mPostEditor->getText();
    for (char& c : text)
    {
        if (c == '\n' || c == '\r') c = ' ';
    }
    if (text.find_first_not_of(' ') == std::string::npos)
    {
        mPostLen->setText(LLStringUtil::null);
        return;
    }
    // counted the way Send in world will send it
    if (gSavedSettings.getString("RPAssistPostVia") != "avatar")
    {
        text = llformat("/%d ", llmax(1, gSavedSettings.getS32("RPAssistEmoteChannel"))) + text;
    }
    S32 bytes = 0, parts = 0, limit = 1023;
    FSRPAssist::lengthInfo(text, bytes, parts, limit);
    mPostLen->setText(parts > 1 ? llformat("%d bytes, sent as %d lines", bytes, parts)
                                : llformat("%d bytes, one line", bytes));
    mPostLen->setColor(parts > 1 ? LLColor4(1.f, 0.72f, 0.3f, 1.f) : LLColor4(0.65f, 0.75f, 0.8f, 1.f));
}

void FSFloaterRPAssist::onCheckContinuity()
{
    FSRPAssist& rp = FSRPAssist::instance();
    if (!rp.hasApiKey())
    {
        setLocalStatus("The continuity check uses AI help, which is optional: set up an AI service on the Settings tab to use it.");
        return;
    }
    LLButton* btn = getChild<LLButton>("check_btn");
    btn->setEnabled(false);
    LLHandle<LLFloater> handle = getHandle();
    rp.checkContinuity(mPostEditor->getText(), [handle](bool ok, const std::string& message)
    {
        if (FSFloaterRPAssist* self = dynamic_cast<FSFloaterRPAssist*>(handle.get()))
        {
            self->getChild<LLButton>("check_btn")->setEnabled(FSRPAssist::instance().hasApiKey());
            self->setLocalStatus(ok ? "Continuity check done. Claude can be wrong; you decide what to change." : message);
        }
        if (ok) LLNotificationsUtil::add("GenericAlert", LLSD().with("MESSAGE", "Continuity check\n\n" + message));
    });
}

void FSFloaterRPAssist::onCopyPost()
{
    const LLWString w = utf8str_to_wstring(mPostEditor->getText());
    LLClipboard::instance().copyToClipboard(w, 0, (S32)w.size());
    setLocalStatus("Copied.");
}

// ---------------------------------------------------------------------------- highlights

void FSFloaterRPAssist::refreshHighlights()
{
    const FSRPAssist& rp = FSRPAssist::instance();
    mHighlightsLog->clear();
    const LLColor4 dim(0.6f, 0.6f, 0.6f, 1.f);
    const LLColor4 star(1.0f, 0.85f, 0.35f, 1.f);
    const LLColor4 text_col(0.92f, 0.92f, 0.92f, 1.f);
    bool first = true;
    S32 shown = 0;
    for (auto it = rp.highlights().rbegin(); it != rp.highlights().rend() && shown < 25; ++it, ++shown)
    {
        const FSRPAssist::Highlight& h = *it;
        mHighlightsLog->appendText("[" + h.time + "] ", !first, colored(dim));
        first = false;
        mHighlightsLog->appendText(h.speaker, false, colored(speakerColor(h.speaker)));
        if (h.recap) mHighlightsLog->appendText("  (recap)", false, colored(dim));
        if (h.for_you) mHighlightsLog->appendText("  * involves you", false, colored(star));
        for (const std::string& b : h.bullets)
        {
            mHighlightsLog->appendText("   - " + b, true, colored(text_col));
        }
    }
    if (first)
    {
        mHighlightsLog->appendText(rp.watchList().empty()
            ? "Add names to watch, and each of their in-character posts is summarised here."
            : "Nothing yet. Posts from the people you watch are summarised here.", false, colored(dim));
    }
    if (rp.highlightsBusy()) mHighlightsLog->appendText("Summarising...", true, colored(dim));
}

// ---------------------------------------------------------------------------- characters

void FSFloaterRPAssist::refreshProfiles()
{
    const std::vector<LLSD> profiles = FSRPAssist::instance().listProfiles();
    mProfileList->deleteAllItems();
    bool found = false;
    for (const LLSD& p : profiles)
    {
        mProfileList->addSimpleElement(p["label"].asString() + (p["temp"].asBoolean() ? std::string("  (test)")
                                       : p["draft"].asBoolean() ? std::string("  (draft)") : std::string()),
                                       ADD_BOTTOM, LLSD(p["id"].asString()));
        if (p["id"].asString() == mEditPid) found = true;
    }
    if (found)
    {
        mProfileList->selectByValue(LLSD(mEditPid));
    }
    else if (!mEditPid.empty())
    {
        mEditPid.clear();
        loadProfileFields(LLSD());
    }
}

void FSFloaterRPAssist::onProfileSelect()
{
    mEditPid = mProfileList->getSelectedValue().asString();
    loadProfileFields(FSRPAssist::instance().getProfile(mEditPid));
    mViewSid.clear();
    mSourceText->clear();
    refreshSources();
}

void FSFloaterRPAssist::loadProfileFields(const LLSD& p)
{
    getChild<LLLineEditor>("f_label")->setText(p["label"].asString());
    getChild<LLLineEditor>("f_character_name")->setText(p["character_name"].asString());
    getChild<LLLineEditor>("f_aliases")->setText(listToCsv(p["aliases"]));
    getChild<LLTextEditor>("f_regions")->setText(listToLines(p["regions"]));
    getChild<LLComboBox>("f_default_length")->selectByValue(LLSD(p.has("default_length") ? p["default_length"].asString() : std::string("medium")));
    getChild<LLSpinCtrl>("f_num_options")->set((F32)(p.has("num_options") ? p["num_options"].asInteger() : 3));
    getChild<LLTextEditor>("f_style_notes")->setText(p["style_notes"].asString());
    getChild<LLTextEditor>("f_notes")->setText(p["notes"].asString());
    getChild<LLLineEditor>("f_titler_title")->setText(p["titler_title"].asString());
    getChild<LLTextEditor>("f_titler_lines")->setText(p["titler_lines"].asString());
}

void FSFloaterRPAssist::onProfileNew()
{
    mEditPid.clear();
    mProfileList->deselectAllItems();
    loadProfileFields(LLSD());
    refreshSources();
    setLocalStatus("New character: fill in the fields, then Save.");
}

void FSFloaterRPAssist::onProfileSave()
{
    LLSD f;
    if (!mEditPid.empty()) f["id"] = mEditPid;
    f["label"] = getChild<LLLineEditor>("f_label")->getText();
    f["character_name"] = getChild<LLLineEditor>("f_character_name")->getText();
    f["aliases"] = getChild<LLLineEditor>("f_aliases")->getText();
    f["regions"] = getChild<LLTextEditor>("f_regions")->getText();
    f["default_length"] = getChild<LLComboBox>("f_default_length")->getValue().asString();
    f["num_options"] = (S32)getChild<LLSpinCtrl>("f_num_options")->get();
    f["style_notes"] = getChild<LLTextEditor>("f_style_notes")->getText();
    f["notes"] = getChild<LLTextEditor>("f_notes")->getText();
    f["titler_title"] = getChild<LLLineEditor>("f_titler_title")->getText();
    f["titler_lines"] = getChild<LLTextEditor>("f_titler_lines")->getText();
    try
    {
        LLSD saved = FSRPAssist::instance().saveProfile(f);
        mEditPid = saved["id"].asString();
        refreshProfiles();
        setLocalStatus("Saved " + saved["label"].asString() + ".");
    }
    catch (const std::exception& e)
    {
        setLocalStatus(std::string("Couldn't save: ") + e.what());
    }
}

void FSFloaterRPAssist::onProfileDelete()
{
    if (mEditPid.empty()) return;
    const std::string pid = mEditPid;
    const std::string label = getChild<LLLineEditor>("f_label")->getText();
    LLHandle<LLFloater> handle = getHandle();
    LLNotificationsUtil::add("GenericAlertYesCancel",
        LLSD().with("MESSAGE", "Delete the character \"" + label + "\" and all its sources? This can't be undone."),
        LLSD(),
        [handle, pid](const LLSD& notification, const LLSD& response)
        {
            if (LLNotificationsUtil::getSelectedOption(notification, response) != 0) return false;
            FSRPAssist::instance().deleteProfile(pid);
            if (auto* floater = static_cast<FSFloaterRPAssist*>(handle.get()))
            {
                floater->mEditPid.clear();
                floater->loadProfileFields(LLSD());
                floater->refreshProfiles();
                floater->refreshSources();
            }
            return false;
        });
}

void FSFloaterRPAssist::onProfileImport()
{
    (new RPAssistFilePicker(getHandle(), PICK_IMPORT, true))->getFile();
}

void FSFloaterRPAssist::onFilesPicked(EPick what, const std::vector<std::string>& files)
{
    if (what == PICK_EXPORT)
    {
        try
        {
            FSRPAssist::instance().exportScene(files[0], gSavedSettings.getBOOL("RPAssistExportOOC"));
            setLocalStatus("Scene saved to " + files[0]);
        }
        catch (const std::exception& e)
        {
            setLocalStatus(e.what());
        }
        return;
    }
    if (what == PICK_APP_IMAGES)
    {
        onAppAddImages(files);
        return;
    }
    if (what == PICK_IMPORT)
    {
        std::string report;
        FSRPAssist::instance().importProfiles(files, report);
        refreshProfiles();
        setLocalStatus(report);
        return;
    }
    if (mEditPid.empty())
    {
        setLocalStatus("Pick a character on the Characters tab first.");
        return;
    }
    try
    {
        for (const std::string& f : files) FSRPAssist::instance().addSourceFile(mEditPid, f);
        setLocalStatus("File added.");
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
    refreshSources();
}

// ---------------------------------------------------------------------------- sources

void FSFloaterRPAssist::refreshSources()
{
    const std::string keep = selectedSourceId();
    mSourceList->deleteAllItems();
    LLSD p = mEditPid.empty() ? LLSD() : FSRPAssist::instance().getProfile(mEditPid);
    getChild<LLTextBox>("sources_for_text")->setText(p.isMap()
        ? "Sources for " + p["label"].asString() + " (character sheets, sim lore, notes)"
        : std::string("Pick a character on the Characters tab to see its sources."));
    if (!p.isMap()) return;
    for (const auto& s : llsd::inArray(p["sources"]))
    {
        LLSD row;
        row["value"] = s["id"].asString();
        row["columns"][0]["column"] = "title";
        row["columns"][0]["value"] = s["title"].asString();
        row["columns"][1]["column"] = "type";
        row["columns"][1]["value"] = s["type"].asString();
        row["columns"][2]["column"] = "chars";
        row["columns"][2]["value"] = llformat("%d", (S32)s["text"].asString().size());
        row["columns"][3]["column"] = "status";
        row["columns"][3]["value"] = s["error"].asString().empty() ? std::string("ok") : s["error"].asString();
        mSourceList->addElement(row);
    }
    if (!keep.empty()) mSourceList->selectByValue(LLSD(keep));
}

std::string FSFloaterRPAssist::selectedSourceId() const
{
    return mSourceList ? mSourceList->getSelectedValue().asString() : std::string();
}

void FSFloaterRPAssist::onSourceView()
{
    const std::string sid = selectedSourceId();
    LLSD p = FSRPAssist::instance().getProfile(mEditPid);
    for (const auto& s : llsd::inArray(p["sources"]))
    {
        if (s["id"].asString() != sid) continue;
        mViewSid = sid;
        mSourceText->setText(s["text"].asString());
        setLocalStatus("Editing \"" + s["title"].asString() + "\". Change the text, then Save text.");
        return;
    }
}

void FSFloaterRPAssist::onSourceRefresh()
{
    const std::string sid = selectedSourceId();
    if (mEditPid.empty() || sid.empty()) return;
    setLocalStatus("Fetching...");
    LLHandle<LLFloater> handle = getHandle();
    FSRPAssist::instance().refreshSource(mEditPid, sid, [handle](bool, const std::string& msg)
    {
        if (auto* floater = static_cast<FSFloaterRPAssist*>(handle.get())) floater->setLocalStatus(msg);
    });
}

void FSFloaterRPAssist::onSourceRemove()
{
    const std::string sid = selectedSourceId();
    if (mEditPid.empty() || sid.empty()) return;
    FSRPAssist::instance().removeSource(mEditPid, sid);
    if (mViewSid == sid)
    {
        mViewSid.clear();
        mSourceText->clear();
    }
}

void FSFloaterRPAssist::onSourceAddUrl()
{
    LLLineEditor* url = getChild<LLLineEditor>("src_url");
    if (mEditPid.empty())
    {
        setLocalStatus("Pick a character on the Characters tab first.");
        return;
    }
    if (url->getText().empty()) return;
    setLocalStatus("Fetching " + url->getText() + " ...");
    LLHandle<LLFloater> handle = getHandle();
    FSRPAssist::instance().addSourceUrl(mEditPid, url->getText(), "", [handle](bool ok, const std::string& msg)
    {
        if (auto* floater = static_cast<FSFloaterRPAssist*>(handle.get()))
        {
            floater->setLocalStatus(msg);
            if (ok) floater->getChild<LLLineEditor>("src_url")->clear();
        }
    });
}

void FSFloaterRPAssist::onSourceAddPaste()
{
    if (mEditPid.empty())
    {
        setLocalStatus("Pick a character on the Characters tab first.");
        return;
    }
    try
    {
        FSRPAssist::instance().addSourceText(mEditPid, getChild<LLLineEditor>("src_title")->getText(), mSourceText->getText());
        getChild<LLLineEditor>("src_title")->clear();
        mSourceText->clear();
        mViewSid.clear();
        setLocalStatus("Pasted text added.");
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
}

void FSFloaterRPAssist::onSourceAddFile()
{
    if (mEditPid.empty())
    {
        setLocalStatus("Pick a character on the Characters tab first.");
        return;
    }
    (new RPAssistFilePicker(getHandle(), PICK_SOURCE_FILE, true))->getFile();
}

void FSFloaterRPAssist::onSourceSaveText()
{
    if (mEditPid.empty() || mViewSid.empty())
    {
        setLocalStatus("Select a source and click View / edit first. To add new text, use Add pasted text.");
        return;
    }
    FSRPAssist::instance().updateSourceText(mEditPid, mViewSid, mSourceText->getText());
    setLocalStatus("Source text saved.");
}

// ---------------------------------------------------------------------------- character builder

void FSFloaterRPAssist::refreshBuilderLists()
{
    LLComboBox* sel = getChild<LLComboBox>("builder_select");
    LLComboBox* lore = getChild<LLComboBox>("builder_lore");
    const std::string keep_lore = lore->getValue().asString();
    sel->removeall();
    lore->removeall();
    sel->add("New character", LLSD(""));
    lore->add("Setting lore: none", LLSD(""));
    for (const LLSD& p : FSRPAssist::instance().listProfiles())
    {
        const std::string id = p["id"].asString();
        sel->add(p["label"].asString() + (p["draft"].asBoolean() ? std::string("  (draft)") : std::string()), LLSD(id));
        if (p["sources"].isArray() && p["sources"].size() > 0) lore->add("Lore from " + p["label"].asString(), LLSD(id));
    }
    sel->selectByValue(LLSD(mBuilderPid));
    lore->selectByValue(LLSD(keep_lore));
    const LLSD cur = mBuilderPid.empty() ? LLSD() : FSRPAssist::instance().getProfile(mBuilderPid);
    getChild<LLButton>("builder_opendoc_btn")->setEnabled(cur.isMap() && !cur["doc_url"].asString().empty());
    getChild<LLButton>("builder_export_btn")->setEnabled(cur.isMap());
    getChild<LLButton>("builder_undo_btn")->setEnabled(mBuilderUndo.isMap());
    getChild<LLButton>("builder_develop_btn")->setEnabled(FSRPAssist::instance().hasApiKey() && !FSRPAssist::instance().builderBusy());
}

void FSFloaterRPAssist::loadSheet(const LLSD& sheet)
{
    for (const auto& f : FSRPAssist::sheetFields())
    {
        if (LLUICtrl* ctrl = findChild<LLUICtrl>("b_" + f.first)) ctrl->setValue(LLSD(sheet[f.first].asString()));
    }
}

LLSD FSFloaterRPAssist::sheetFromFields() const
{
    LLSD sheet = LLSD::emptyMap();
    for (const auto& f : FSRPAssist::sheetFields())
    {
        if (LLUICtrl* ctrl = findChild<LLUICtrl>("b_" + f.first)) sheet[f.first] = ctrl->getValue().asString();
    }
    return sheet;
}

void FSFloaterRPAssist::onBuilderSelect()
{
    mBuilderPid = getChild<LLComboBox>("builder_select")->getValue().asString();
    mBuilderUndo = LLSD();
    mPendingAIFields.clear();
    loadSheet(mBuilderPid.empty() ? LLSD::emptyMap() : FSRPAssist::instance().sheetFor(mBuilderPid));
    // a character's own sources are the natural lore for it
    LLSD p = FSRPAssist::instance().getProfile(mBuilderPid);
    if (p.isMap() && p["sources"].isArray() && p["sources"].size() > 0)
    {
        getChild<LLComboBox>("builder_lore")->selectByValue(LLSD(mBuilderPid));
    }
    refreshBuilderLists();
}

void FSFloaterRPAssist::onBuilderDevelop()
{
    LLLineEditor* ask = getChild<LLLineEditor>("builder_ask");
    const LLSD sheet = sheetFromFields();
    mBuilderUndo = sheet;
    LLHandle<LLFloater> handle = getHandle();
    getChild<LLButton>("builder_develop_btn")->setEnabled(false);
    FSRPAssist::instance().developCharacter(sheet, ask->getText(), getChild<LLComboBox>("builder_lore")->getValue().asString(),
        [handle](bool ok, const LLSD& result, const std::string& message)
    {
        auto* floater = static_cast<FSFloaterRPAssist*>(handle.get());
        if (!floater) return;
        if (ok)
        {
            // remember which fields Claude wrote: some sims don't accept AI-written applications
            for (const auto& f : FSRPAssist::sheetFields())
            {
                const std::string now = result[f.first].asString();
                if (!now.empty() && now != floater->mBuilderUndo[f.first].asString()
                    && std::find(floater->mPendingAIFields.begin(), floater->mPendingAIFields.end(), f.first) == floater->mPendingAIFields.end())
                {
                    floater->mPendingAIFields.push_back(f.first);
                }
            }
            floater->loadSheet(result);
            floater->getChild<LLLineEditor>("builder_ask")->clear();
            floater->setLocalStatus(message.empty() ? std::string("Updated. Undo puts back the previous version.") : message);
        }
        else
        {
            floater->mBuilderUndo = LLSD();
            floater->setLocalStatus("Character builder: " + message);
        }
        floater->refreshBuilderLists();
    });
    setLocalStatus("Claude is working on the character...");
}

void FSFloaterRPAssist::onBuilderUndo()
{
    if (!mBuilderUndo.isMap()) return;
    loadSheet(mBuilderUndo);
    mBuilderUndo = LLSD();
    mPendingAIFields.clear();
    refreshBuilderLists();
    setLocalStatus("Put back the previous version.");
}

void FSFloaterRPAssist::onBuilderSave(bool use_in_rp)
{
    try
    {
        // a character waiting on the sim admins stays a draft until its application is approved
        bool held = false;
        if (use_in_rp && !mBuilderPid.empty())
        {
            const LLSD app = FSRPAssist::instance().applicationFor(mBuilderPid);
            held = app.has("status") && !FSRPApp::statusAllowsPlay(app);
            if (held) use_in_rp = false;
        }
        LLSD p = FSRPAssist::instance().saveSheet(mBuilderPid, sheetFromFields(), use_in_rp);
        mBuilderPid = p["id"].asString();
        markAIFields(mBuilderPid);
        if (use_in_rp)
        {
            LLSD app = FSRPAssist::instance().applicationFor(mBuilderPid);
            if (app["status"].asString() == "Approved")
            {
                app["status"] = "Active";
                app["activated_when"] = LLDate::now().secondsSinceEpoch();
                FSRPAssist::instance().saveApplication(mBuilderPid, app);
            }
        }
        refreshBuilderLists();
        refreshProfiles();
        if (held)
        {
            const LLSD app = FSRPAssist::instance().applicationFor(mBuilderPid);
            setLocalStatus("Saved. " + p["character_name"].asString() + "'s application is " + app["status"].asString()
                           + ": activate it on the Application tab once the sim admins approve it.");
            return;
        }
        if (!use_in_rp)
        {
            setLocalStatus("Draft saved. It isn't used in any sim until you click Use in RP.");
            return;
        }
        const std::string regions = getChild<LLUICtrl>("b_regions")->getValue().asString();
        const bool here = FSRPAssist::instance().currentProfile()["id"].asString() == mBuilderPid;
        setLocalStatus(here ? p["character_name"].asString() + " is ready and active here."
                     : regions.empty() ? p["character_name"].asString() + " is ready. Add regions, or pick it at the top to use it here."
                     : p["character_name"].asString() + " is ready for: " + regions + ". Pick it at the top to use it elsewhere.");
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
}

void FSFloaterRPAssist::onBuilderExport()
{
    try
    {
        LLSD p = FSRPAssist::instance().saveSheet(mBuilderPid, sheetFromFields(), false);
        mBuilderPid = p["id"].asString();
        markAIFields(mBuilderPid);
        setLocalStatus("Saved to " + FSRPAssist::instance().exportSheet(mBuilderPid));
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
}

void FSFloaterRPAssist::onBuilderGoogleDocs()
{
    const LLWString w = utf8str_to_wstring(FSRPAssist::formatSheet(sheetFromFields()));
    LLClipboard::instance().copyToClipboard(w, 0, (S32)w.size());
    LLWeb::loadURLExternal("https://docs.new");
    setLocalStatus("Copied. Paste it into the new Google Doc (Ctrl+V). Or ask Claude to save it to your Google Drive.");
}

void FSFloaterRPAssist::markAIFields(const std::string& pid)
{
    if (pid.empty() || mPendingAIFields.empty()) return;
    LLSD app = FSRPAssist::instance().applicationFor(pid);
    for (const std::string& k : mPendingAIFields) app["ai_fields"][k] = true;
    mPendingAIFields.clear();
    FSRPAssist::instance().saveApplication(pid, app);
}

// ---------------------------------------------------------------------------- character application

bool FSFloaterRPAssist::appTabVisible()
{
    return getChild<LLTabContainer>("rp_tabs")->getCurrentPanel() == getChild<LLPanel>("application_tab");
}

S32 FSFloaterRPAssist::selectedImage() const
{
    LLScrollListItem* item = getChild<LLScrollListCtrl>("app_images")->getFirstSelected();
    return item ? item->getValue().asInteger() : -1;
}

void FSFloaterRPAssist::refreshApplication()
{
    FSRPAssist& rp = FSRPAssist::instance();

    // characters
    LLComboBox* sel = getChild<LLComboBox>("app_select");
    sel->removeall();
    std::vector<std::string> ids;
    for (const LLSD& p : rp.listProfiles())
    {
        const std::string id = p["id"].asString();
        sel->add(p["label"].asString(), LLSD(id));
        ids.push_back(id);
    }
    auto has = [&ids](const std::string& id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
    if (!has(mAppPid)) mAppPid = has(mBuilderPid) ? mBuilderPid : (ids.empty() ? std::string() : ids.front());
    if (ids.empty()) sel->add("No characters yet", LLSD(""));
    sel->selectByValue(LLSD(mAppPid));

    const bool any = !mAppPid.empty();
    const LLSD app = any ? rp.applicationFor(mAppPid) : LLSD::emptyMap();
    const LLSD sheet = any ? rp.sheetFor(mAppPid) : LLSD::emptyMap();
    const std::string status = app["status"].asString().empty() ? std::string("Draft") : app["status"].asString();

    LLComboBox* st = getChild<LLComboBox>("app_status");
    st->removeall();
    for (const std::string& s : FSRPApp::statuses()) st->add(s, LLSD(s));
    st->selectByValue(LLSD(status));
    getChild<LLCheckBoxCtrl>("app_no_approval")->set(app["no_approval"].asBoolean());

    // template
    const FSRPApp::Template t = FSRPApp::loadTemplate(app["template"].asString());
    LLComboBox* tc = getChild<LLComboBox>("app_template");
    tc->removeall();
    for (const std::string& name : FSRPApp::listTemplates()) tc->add(name, LLSD(name));
    tc->selectByValue(LLSD(t.file.empty() ? std::string("Generic") : t.file));
    getChild<LLButton>("app_rules_btn")->setEnabled(!t.rules_url.empty());
    getChild<LLButton>("app_apply_btn")->setEnabled(!t.apply_url.empty());

    // checklist
    LLScrollListCtrl* list = getChild<LLScrollListCtrl>("app_checklist");
    list->deleteAllItems();
    S32 problems = 0;
    S32 ai_count = 0;
    const LLColor4 bad(0.75f, 0.15f, 0.05f, 1.f);
    if (any)
    {
        for (const FSRPApp::Check& ck : FSRPApp::checklist(t, sheet, app, problems))
        {
            LLSD row;
            row["value"] = ck.key;
            row["columns"][0]["column"] = "label";
            row["columns"][0]["value"] = ck.label;
            row["columns"][1]["column"] = "state";
            row["columns"][1]["value"] = ck.state;
            if (ck.ai) ++ai_count;
            if (LLScrollListItem* item = list->addElement(row))
            {
                if (!ck.ok)
                {
                    if (LLScrollListCell* cell = item->getColumn(1)) cell->setColor(bad);
                }
            }
        }
        if (!mAppFieldKey.empty()) list->selectByValue(LLSD(mAppFieldKey));
    }

    // pictures
    LLScrollListCtrl* imgs = getChild<LLScrollListCtrl>("app_images");
    const S32 keep_img = selectedImage();
    imgs->deleteAllItems();
    S32 n = 0;
    if (app["images"].isArray())
    {
        for (const LLSD& img : llsd::inArray(app["images"]))
        {
            LLSD row;
            row["value"] = n;
            row["columns"][0]["column"] = "num";
            row["columns"][0]["value"] = llformat("%d", n + 1);
            row["columns"][1]["column"] = "caption";
            const std::string cap = img["caption"].asString();
            row["columns"][1]["value"] = (n == 0 ? std::string("Portrait: ") : std::string()) + (cap.empty() ? img["file"].asString() : cap);
            imgs->addElement(row);
            ++n;
        }
    }
    if (keep_img >= 0 && keep_img < n) imgs->selectByValue(LLSD(keep_img));

    // submission
    std::string info = "Not submitted yet";
    if (app["submitted_when"].asReal() > 0.0)
    {
        info = "Sent " + localDate(app["submitted_when"].asReal());
        if (app["versions"].isArray()) info += llformat(" (version %d)", (S32)app["versions"].size());
    }
    getChild<LLTextBox>("app_submitted_info")->setText(info);

    LLComboBox* vc = getChild<LLComboBox>("app_versions");
    const S32 keep_ver = vc->getValue().isDefined() ? vc->getValue().asInteger() : -1;
    vc->removeall();
    vc->add("Current text", LLSD(-1));
    S32 nv = 0;
    if (app["versions"].isArray())
    {
        for (const LLSD& v : llsd::inArray(app["versions"]))
        {
            vc->add(llformat("Version %d", nv + 1) + " (" + localDate(v["time"].asReal()) + ")", LLSD(nv));
            ++nv;
        }
    }
    vc->selectByValue(LLSD(keep_ver < nv ? keep_ver : -1));

    // the editable boxes are only reloaded for a different character, so typing isn't lost
    if (mAppLoadedPid != mAppPid)
    {
        mAppLoadedPid = mAppPid;
        getChild<LLLineEditor>("app_where")->setText(app["submitted_where"].asString());
        getChild<LLTextEditor>("app_admin_notes")->setText(app["admin_notes"].asString());
        getChild<LLLineEditor>("app_img_caption")->clear();
        loadAppField();
    }

    // summary and buttons
    std::string summary;
    if (!any) summary = "Write a character on the Builder tab and save it, then come back here.";
    else
    {
        summary = problems == 0 ? std::string("Ready to send.") : llformat("%d item%s to fix before sending.", problems, problems == 1 ? "" : "s");
        if (ai_count > 0) summary += llformat(" %d AI-drafted.", ai_count);
        summary += " Status: " + status + (app["no_approval"].asBoolean() ? std::string(" (no approval needed)") : std::string());
    }
    getChild<LLTextBox>("app_summary")->setText(summary);
    for (const char* name : { "app_status", "app_no_approval", "app_template", "app_checklist", "app_images", "app_img_add",
                              "app_img_up", "app_img_view", "app_img_remove", "app_img_caption", "app_field_text", "app_field_save",
                              "app_field_copy", "app_text_copy", "app_discord_btn", "app_docx_btn", "app_where", "app_submit_btn",
                              "app_admin_notes", "app_notes_save", "app_versions" })
    {
        getChild<LLUICtrl>(name)->setEnabled(any);
    }
    if (mAppFieldKey.empty() || mAppFieldKey == "_images")
    {
        getChild<LLUICtrl>("app_field_text")->setEnabled(false);
        getChild<LLUICtrl>("app_field_save")->setEnabled(false);
    }
    getChild<LLButton>("app_activate_btn")->setEnabled(any && FSRPApp::statusAllowsPlay(app));
    getChild<LLButton>("app_activate_btn")->setLabel(status == "Active" ? std::string("Update in play") : std::string("Activate"));

    mDiscordParts.clear();
    mDiscordNext = 0;
    getChild<LLButton>("app_discord_btn")->setLabel(std::string("Copy for Discord"));
}

void FSFloaterRPAssist::loadAppField()
{
    LLTextBox* title = getChild<LLTextBox>("app_field_title");
    LLTextEditor* text = getChild<LLTextEditor>("app_field_text");
    LLTextBox* hint = getChild<LLTextBox>("app_hint");
    if (mAppPid.empty() || mAppFieldKey.empty() || mAppFieldKey == "_images")
    {
        title->setText(mAppFieldKey == "_images" ? std::string("Pictures") : std::string("Pick a question above"));
        text->clear();
        text->setEnabled(false);
        getChild<LLButton>("app_field_save")->setEnabled(false);
        hint->setText(mAppFieldKey == "_images"
            ? std::string("Add your pictures on the right: SL snapshots, enhanced versions, scenes. The first one is the portrait.")
            : std::string("Pick a question to see its hint and word limits."));
        return;
    }
    FSRPAssist& rp = FSRPAssist::instance();
    const LLSD app = rp.applicationFor(mAppPid);
    const FSRPApp::Template t = FSRPApp::loadTemplate(app["template"].asString());
    const FSRPApp::Field* f = findField(t, mAppFieldKey);
    if (!f)
    {
        mAppFieldKey.clear();
        loadAppField();
        return;
    }
    title->setText(f->label + (f->required ? std::string(" (required)") : std::string()));
    text->setEnabled(true);
    getChild<LLButton>("app_field_save")->setEnabled(true);
    text->setText(FSRPApp::answerFor(*f, rp.sheetFor(mAppPid), app));

    std::string h = f->hint;
    std::string limits;
    if (f->min_words > 0 && f->max_words > 0) limits = llformat("%d to %d words.", f->min_words, f->max_words);
    else if (f->min_words > 0) limits = llformat("At least %d words.", f->min_words);
    else if (f->max_words > 0) limits = llformat("At most %d words.", f->max_words);
    if (!limits.empty()) h += (h.empty() ? "" : "\n") + limits;
    h += (h.empty() ? "" : "\n") + std::string(f->on_sheet ? "From the Builder; saving here updates the character." : "An answer for this sim's form only.");
    if (app["ai_fields"].has(f->key)) h += "\nDrafted by the AI. Many sims want applications in your own words: check the rules, and rewrite it if they ask.";
    hint->setText(h);
}

void FSFloaterRPAssist::onAppFieldSave()
{
    if (mAppPid.empty() || mAppFieldKey.empty() || mAppFieldKey == "_images") return;
    FSRPAssist& rp = FSRPAssist::instance();
    try
    {
        LLSD app = rp.applicationFor(mAppPid);
        const FSRPApp::Template t = FSRPApp::loadTemplate(app["template"].asString());
        const FSRPApp::Field* f = findField(t, mAppFieldKey);
        if (!f) return;
        const std::string value = getChild<LLTextEditor>("app_field_text")->getText();
        if (f->on_sheet)
        {
            LLSD sheet = rp.sheetFor(mAppPid);
            sheet[f->key] = value;
            const LLSD p = rp.getProfile(mAppPid);
            rp.saveSheet(mAppPid, sheet, p.isMap() && !p["draft"].asBoolean());   // an active character stays active
            if (mBuilderPid == mAppPid)
            {
                if (LLUICtrl* ctrl = findChild<LLUICtrl>("b_" + f->key)) ctrl->setValue(LLSD(value));
            }
            app = rp.applicationFor(mAppPid);
        }
        else
        {
            app["extra"][f->key] = value;
        }
        if (app["ai_fields"].has(f->key)) app["ai_fields"].erase(f->key);   // the player has been over it
        rp.saveApplication(mAppPid, app);
        refreshApplication();
        setLocalStatus("Saved: " + f->label + ".");
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
}

void FSFloaterRPAssist::onAppStatus()
{
    if (mAppPid.empty()) return;
    const std::string s = getChild<LLComboBox>("app_status")->getValue().asString();
    if (s == "Active")
    {
        onAppActivate();
        return;
    }
    LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
    if (app["status"].asString() == s) return;
    app["status"] = s;
    LLSD h;
    h["time"] = LLDate::now().secondsSinceEpoch();
    h["status"] = s;
    app["history"].append(h);
    FSRPAssist::instance().saveApplication(mAppPid, app);
    refreshApplication();
    const std::string name = FSRPAssist::instance().sheetFor(mAppPid)["name"].asString();
    if (s == "Approved") setLocalStatus("Approved. Click Activate to put " + name + " into play.");
    else if (s == "Changes requested") setLocalStatus("Note what the admins asked for in Admin notes, fix the answers, then send it again.");
    else setLocalStatus("Status: " + s + ".");
}

void FSFloaterRPAssist::onAppActivate()
{
    if (mAppPid.empty()) return;
    FSRPAssist& rp = FSRPAssist::instance();
    try
    {
        LLSD app = rp.applicationFor(mAppPid);
        if (!FSRPApp::statusAllowsPlay(app))
        {
            refreshApplication();
            setLocalStatus("Not approved yet. Set the status to Approved when the sim admins approve it, or tick 'This sim needs no approval'.");
            return;
        }
        const LLSD p = rp.saveSheet(mAppPid, rp.sheetFor(mAppPid), true);
        app = rp.applicationFor(mAppPid);
        app["status"] = "Active";
        app["activated_when"] = LLDate::now().secondsSinceEpoch();
        rp.saveApplication(mAppPid, app);
        refreshApplication();
        const bool here = rp.currentProfile()["id"].asString() == mAppPid;
        setLocalStatus(p["character_name"].asString() + (here ? " is active here." : " is active. Add regions on the Builder tab, or pick it at the top to play it here."));
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
}

void FSFloaterRPAssist::onAppAddImages(const std::vector<std::string>& files)
{
    if (mAppPid.empty()) return;
    FSRPAssist& rp = FSRPAssist::instance();
    try
    {
        const std::string dir = rp.characterImageDir(mAppPid);
        LLSD app = rp.applicationFor(mAppPid);
        if (!app["images"].isArray()) app["images"] = LLSD::emptyArray();
        S32 added = 0, skipped = 0;
        for (const std::string& src : files)
        {
            if (!FSRPApp::isSupportedImage(src))
            {
                ++skipped;
                continue;
            }
            const std::string base = FSRPApp::safeFileName(gDirUtilp->getBaseFileName(src, true));
            const std::string ext = gDirUtilp->getExtension(src);
            std::string name = base + "." + ext;
            for (S32 k = 2; LLFile::isfile(gDirUtilp->add(dir, name)); ++k) name = base + llformat("-%d.", k) + ext;
            if (!LLFile::copy(src, gDirUtilp->add(dir, name)))
            {
                ++skipped;
                continue;
            }
            LLSD img;
            img["file"] = name;
            img["caption"] = "";
            app["images"].append(img);
            ++added;
        }
        rp.saveApplication(mAppPid, app);
        refreshApplication();
        std::string msg = llformat("Added %d picture%s.", added, added == 1 ? "" : "s");
        if (skipped) msg += llformat(" Skipped %d: only PNG and JPEG go into the Word file, so save others as one of those.", skipped);
        if (added) msg += " Select one to give it a caption.";
        setLocalStatus(msg);
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
}

void FSFloaterRPAssist::onAppImageUp()
{
    const S32 i = selectedImage();
    if (mAppPid.empty() || i <= 0) return;
    LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
    LLSD imgs = LLSD::emptyArray();
    for (S32 k = 0; k < (S32)app["images"].size(); ++k)
    {
        if (k == i - 1) imgs.append(app["images"][i]);
        else if (k == i) imgs.append(app["images"][i - 1]);
        else imgs.append(app["images"][k]);
    }
    app["images"] = imgs;
    FSRPAssist::instance().saveApplication(mAppPid, app);
    refreshApplication();
    getChild<LLScrollListCtrl>("app_images")->selectByValue(LLSD(i - 1));
}

void FSFloaterRPAssist::onAppImageRemove()
{
    const S32 i = selectedImage();
    if (mAppPid.empty() || i < 0) return;
    LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
    LLSD imgs = LLSD::emptyArray();
    for (S32 k = 0; k < (S32)app["images"].size(); ++k)
    {
        if (k != i) imgs.append(app["images"][k]);
    }
    app["images"] = imgs;
    FSRPAssist::instance().saveApplication(mAppPid, app);
    getChild<LLScrollListCtrl>("app_images")->deselectAllItems();
    getChild<LLLineEditor>("app_img_caption")->clear();
    refreshApplication();
    setLocalStatus("Picture taken out of the application. The file stays in the character's folder.");
}

void FSFloaterRPAssist::onAppCaption()
{
    const S32 i = selectedImage();
    if (mAppPid.empty() || i < 0)
    {
        setLocalStatus("Select a picture first, then type its caption.");
        return;
    }
    LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
    if (i >= (S32)app["images"].size()) return;
    app["images"][i]["caption"] = getChild<LLLineEditor>("app_img_caption")->getText();
    FSRPAssist::instance().saveApplication(mAppPid, app);
    refreshApplication();
    setLocalStatus("Caption set.");
}

void FSFloaterRPAssist::onAppSubmit()
{
    if (mAppPid.empty()) return;
    FSRPAssist& rp = FSRPAssist::instance();
    LLSD app = rp.applicationFor(mAppPid);
    const FSRPApp::Template t = FSRPApp::loadTemplate(app["template"].asString());
    S32 problems = 0;
    FSRPApp::checklist(t, rp.sheetFor(mAppPid), app, problems);

    const F64 now = LLDate::now().secondsSinceEpoch();
    const std::string where = getChild<LLLineEditor>("app_where")->getText();
    app["status"] = "Submitted";
    app["submitted_where"] = where;
    app["submitted_when"] = now;
    LLSD v;
    v["time"] = now;
    v["where"] = where;
    v["template"] = t.file;
    v["sheet"] = rp.sheetFor(mAppPid);
    v["extra"] = app["extra"].isMap() ? app["extra"] : LLSD::emptyMap();
    if (!app["versions"].isArray()) app["versions"] = LLSD::emptyArray();
    app["versions"].append(v);
    while (app["versions"].size() > 20) app["versions"].erase(0);      // keep the last 20
    LLSD h;
    h["time"] = now;
    h["status"] = "Submitted";
    app["history"].append(h);
    rp.saveApplication(mAppPid, app);
    refreshApplication();
    std::string msg = "Marked submitted" + (where.empty() ? std::string() : " to " + where) + llformat(". Kept a copy as version %d.", (S32)app["versions"].size());
    if (problems > 0) msg += llformat(" Note: %d checklist item%s still flagged.", problems, problems == 1 ? " was" : "s were");
    setLocalStatus(msg);
}

void FSFloaterRPAssist::onAppNotesSave()
{
    if (mAppPid.empty()) return;
    LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
    app["admin_notes"] = getChild<LLTextEditor>("app_admin_notes")->getText();
    FSRPAssist::instance().saveApplication(mAppPid, app);
    setLocalStatus("Admin notes saved.");
}

void FSFloaterRPAssist::onAppDocx()
{
    if (mAppPid.empty()) return;
    FSRPAssist& rp = FSRPAssist::instance();
    try
    {
        LLSD app = rp.applicationFor(mAppPid);
        LLSD sheet = rp.sheetFor(mAppPid);
        std::string tfile = app["template"].asString();
        std::string suffix;
        const S32 ver = getChild<LLComboBox>("app_versions")->getValue().asInteger();
        if (ver >= 0 && ver < (S32)app["versions"].size())
        {
            const LLSD v = app["versions"][ver];
            sheet = v["sheet"];
            app["extra"] = v["extra"];
            tfile = v["template"].asString();
            suffix = llformat(" v%d", ver + 1);
        }
        const FSRPApp::Template t = FSRPApp::loadTemplate(tfile);
        const std::string dir = gDirUtilp->add(rp.dataDir(), "characters");
        LLFile::mkdir(dir);
        const std::string path = gDirUtilp->add(dir, FSRPApp::safeFileName(sheet["name"].asString()) + " application" + suffix + ".docx");
        FSRPApp::writeDocx(path, t, sheet, app, rp.characterImageDir(mAppPid));
        openWithSystem(dir);
        setLocalStatus("Saved " + gDirUtilp->getBaseFileName(path) + ". Open it in Word or Google Docs to check it before you send it.");
    }
    catch (const std::exception& e)
    {
        setLocalStatus(e.what());
    }
}

void FSFloaterRPAssist::onAppDiscord()
{
    if (mAppPid.empty()) return;
    if (mDiscordParts.empty())
    {
        FSRPAssist& rp = FSRPAssist::instance();
        const LLSD app = rp.applicationFor(mAppPid);
        mDiscordParts = FSRPApp::discordParts(FSRPApp::loadTemplate(app["template"].asString()), rp.sheetFor(mAppPid), app);
        mDiscordNext = 0;
        if (mDiscordParts.empty()) return;
    }
    const size_t total = mDiscordParts.size();
    const size_t i = mDiscordNext;
    copyText(mDiscordParts[i]);
    mDiscordNext = (i + 1) % total;
    LLButton* btn = getChild<LLButton>("app_discord_btn");
    if (total == 1)
    {
        setLocalStatus("Copied. Paste it in Discord, then attach your pictures.");
        mDiscordParts.clear();
        return;
    }
    if (mDiscordNext == 0)
    {
        btn->setLabel(std::string("Copy for Discord"));
        mDiscordParts.clear();
        setLocalStatus(llformat("Copied part %d of %d, the last one. Attach your pictures after it.", (S32)total, (S32)total));
    }
    else
    {
        btn->setLabel(llformat("Copy for Discord (%d/%d)", (S32)mDiscordNext + 1, (S32)total));
        setLocalStatus(llformat("Copied part %d of %d. Paste it in Discord, then click again for the next part.", (S32)i + 1, (S32)total));
    }
}

void FSFloaterRPAssist::openUrlFromTemplate(bool rules)
{
    if (mAppPid.empty()) return;
    const LLSD app = FSRPAssist::instance().applicationFor(mAppPid);
    const FSRPApp::Template t = FSRPApp::loadTemplate(app["template"].asString());
    std::string url = rules ? t.rules_url : t.apply_url;
    if (url.empty()) return;
    if (url.find("://") == std::string::npos) url = "https://" + url;
    LLWeb::loadURLExternal(url);
}

// ---------------------------------------------------------------------------- settings

void FSFloaterRPAssist::refreshSettings()
{
    const FSRPAssist& rp = FSRPAssist::instance();
    const std::string p = FSRPAssist::provider();
    const std::string label = FSRPAssist::providerLabel(p);
    struct Info { const char* id; const char* key_label; const char* placeholder; const char* where; };
    static const Info infos[] = {
        { "anthropic",  "Anthropic API key",  "sk-ant-...",  "Create one at console.anthropic.com (API keys)." },
        { "openai",     "OpenAI API key",     "sk-...",      "Create one at platform.openai.com/api-keys. A ChatGPT subscription doesn't include API use." },
        { "gemini",     "Gemini API key",     "AIza...",     "Create one at aistudio.google.com/apikey." },
        { "openrouter", "OpenRouter key",     "sk-or-...",   "Create one at openrouter.ai/keys. Model names look like openai/gpt-6.2-sol." },
        { "custom",     "Key (if needed)",    "optional",    "Local servers such as Ollama or LM Studio need no key: set the address and model below." },
    };
    const Info* info = &infos[0];
    for (const Info& i : infos) if (p == i.id) info = &i;
    getChild<LLTextBox>("l_api_key")->setText(std::string(info->key_label));
    getChild<LLLineEditor>("api_key_input")->setLabel(std::string(info->placeholder));
    const bool has_key = !rp.apiKeyIsEmpty();
    mApiKeyStatus->setText(has_key
        ? std::string("A key is saved, stored encrypted on this PC. It is only sent to ") + label + "."
        : std::string("No key yet. ") + info->where);
    LLLineEditor* model = getChild<LLLineEditor>("model_input");
    if (!model->hasFocus()) model->setText(gSavedSettings.getString(FSRPAssist::modelSettingFor(p)));
    getChild<LLUICtrl>("l_custom_url")->setVisible(p == "custom");
    getChild<LLUICtrl>("custom_url_input")->setVisible(p == "custom");
    getChild<LLTextBox>("data_dir_text")->setText("Characters and chat logs are stored on this PC in " + rp.dataDir());
    applyAIState();
}

void FSFloaterRPAssist::applyAIState()
{
    static const std::vector<std::string> ai_controls = {
        "draft_notes", "draft_btn", "refine_input", "refine_btn", "check_btn",
        "watch_input", "watch_btn", "recap_btn",
        "draft_length", "recap_combo", "test_partners", "test_direction", "test_count", "test_length",
        "test_reply_btn", "test_auto_reply",
        "builder_ask", "builder_develop_btn" };
    const FSRPAssist& rp = FSRPAssist::instance();
    const bool ready = rp.hasApiKey();
    FSMeltonianTips::markAI(this, ai_controls, ready);
    if (!ready) return;
    // the controls' own conditions
    getChild<LLButton>("draft_btn")->setEnabled(!rp.busy());
    getChild<LLButton>("refine_btn")->setEnabled(!rp.busy() && !rp.display().empty());
    getChild<LLButton>("builder_develop_btn")->setEnabled(!rp.builderBusy());
}

void FSFloaterRPAssist::onApiKeySave()
{
    LLLineEditor* input = getChild<LLLineEditor>("api_key_input");
    std::string key = input->getText();
    LLStringUtil::trim(key);
    if (key.empty()) return;
    FSRPAssist::instance().setApiKey(key);
    input->clear();
    setLocalStatus("API key saved.");
}

void FSFloaterRPAssist::onApiKeyClear()
{
    FSRPAssist::instance().clearApiKey();
    setLocalStatus("API key removed from this PC.");
}

void FSFloaterRPAssist::onApiKeyTest()
{
    setLocalStatus("Testing " + FSRPAssist::providerLabel(FSRPAssist::provider()) + "...");
    LLHandle<LLFloater> handle = getHandle();
    FSRPAssist::instance().testApiKey([handle](bool, const std::string& msg)
    {
        if (auto* floater = static_cast<FSFloaterRPAssist*>(handle.get())) floater->setLocalStatus(msg);
    });
}

// ============================================================================ Roleplay menu

void FSFloaterRPAssist::showTab(const std::string& tab_name)
{
    if (tab_name.empty()) return;
    LLTabContainer* tabs = getChild<LLTabContainer>("rp_tabs");
    if (tabs->getPanelByName(tab_name)) tabs->selectTabByName(tab_name);
}

// static
void FSFloaterRPAssist::registerMenuCallbacks()
{
    LLUICtrl::CommitCallbackRegistry::Registrar& commit = LLUICtrl::CommitCallbackRegistry::defaultRegistrar();
    LLUICtrl::EnableCallbackRegistry::Registrar& enable = LLUICtrl::EnableCallbackRegistry::defaultRegistrar();

    // open RP Assist (or bring it forward) on a tab: parameter "scene_tab", "draft_tab", ...
    commit.add("Meltonian.RPAssistTab", [](LLUICtrl*, const LLSD& param)
    {
        if (auto* floater = LLFloaterReg::showTypedInstance<FSFloaterRPAssist>("fs_rpassist", LLSD(), true))
        {
            floater->showTab(param.asString());
        }
    });

    // "here": RP in this region, "test": test mode
    commit.add("Meltonian.RPToggle", [](LLUICtrl*, const LLSD& param)
    {
        FSRPAssist& rp = FSRPAssist::instance();
        rp.init();
        const std::string what = param.asString();
        if (what == "here") rp.setRpHere(!rp.rpActive());
        else if (what == "test") rp.setTestMode(!rp.testMode());
    });
    enable.add("Meltonian.RPCheck", [](LLUICtrl*, const LLSD& param) -> bool
    {
        FSRPAssist& rp = FSRPAssist::instance();
        const std::string what = param.asString();
        if (what == "here") return rp.rpActive();
        if (what == "test") return rp.testMode();
        return false;
    });

    commit.add("Meltonian.OpenURL", [](LLUICtrl*, const LLSD& param)
    {
        LLWeb::loadURLExternal(param.asString());
    });
}

bool FSFloaterRPAssist::handleToolTip(S32 x, S32 y, MASK mask)
{
    return FSMeltonianTips::handleToolTip(this, x, y, mask) || LLFloater::handleToolTip(x, y, mask);
}
