/**
 * @file fsfloaterrpassist.h
 * @brief The RP Assist window: scene, drafting, highlights, characters, sources, settings.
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

#include <boost/signals2.hpp>
#include <string>
#include <utility>
#include <vector>

class LLButton;
class LLCheckBoxCtrl;
class LLComboBox;
class LLLayoutPanel;
class LLLineEditor;
class LLScrollListCtrl;
class LLSpinCtrl;
class LLTextBox;
class LLTextEditor;

struct FSRPLooksPick;

class FSFloaterRPAssist : public LLFloater
{
public:
    explicit FSFloaterRPAssist(const LLSD& key);
    ~FSFloaterRPAssist() override;

    bool postBuild() override;
    void reshape(S32 width, S32 height, bool called_from_parent = true) override;
    void draw() override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;   // Meltonian tooltip timing
    void onOpen(const LLSD& key) override;

    // Roleplay menu: "Meltonian.RPAssistTab", "Meltonian.RPToggle", "Meltonian.RPCheck", "Meltonian.OpenURL"
    static void registerMenuCallbacks();
    void        showTab(const std::string& tab_name);

    enum EPick { PICK_IMPORT, PICK_SOURCE_FILE, PICK_EXPORT, PICK_APP_IMAGES };
    void onFilesPicked(EPick what, const std::vector<std::string>& files);

private:
    void onEngineChanged(U32 what);

    void refreshAll();
    void refreshTop();
    void refreshScene();
    void refreshRoster();
    void refreshLooks();
    bool selectedLook(FSRPLooksPick& out) const;
    void refreshAlert();
    void refreshDraft();
    void refreshHighlights();
    void refreshProfiles();
    void refreshSources();
    void refreshSettings();
    void refreshStatus();

    // scene / test
    void onCharacterSelect();
    void onTestPost(bool me);
    void onPartnerReply();

    // drafting
    void onDraft();
    void onRefine();
    void onOptionSelect();
    void onSendInWorld();
    void onPostTest();
    void onCopyPost();
    void onCheckContinuity();
    void updatePostLength();

    // characters
    void onProfileSelect();
    void loadProfileFields(const LLSD& p);
    void onProfileNew();
    void onProfileSave();
    void onProfileDelete();
    void onProfileImport();

    // sources
    void onSourceView();
    void onSourceRefresh();
    void onSourceRemove();
    void onSourceAddUrl();
    void onSourceAddPaste();
    void onSourceAddFile();
    void onSourceSaveText();
    std::string selectedSourceId() const;

    // character builder
    void refreshBuilderLists();
    void loadSheet(const LLSD& sheet);
    LLSD sheetFromFields() const;
    void onBuilderSelect();
    void onBuilderDevelop();
    void onBuilderUndo();
    void onBuilderSave(bool use_in_rp);
    void onBuilderExport();
    void onBuilderGoogleDocs();
    void markAIFields(const std::string& pid);

    // character application
    void refreshApplication();
    void loadAppField();
    void onAppStatus();
    void onAppFieldSave();
    void onAppAddImages(const std::vector<std::string>& files);
    void onAppImageUp();
    void onAppImageRemove();
    void onAppCaption();
    void onAppSubmit();
    void onAppNotesSave();
    void onAppDocx();
    void onAppDiscord();
    void onAppActivate();
    void openUrlFromTemplate(bool rules);
    S32  selectedImage() const;
    bool appTabVisible();

    // settings
    void onApiKeySave();
    void onApiKeyClear();
    void onApiKeyTest();

    void setLocalStatus(const std::string& text);
    void applyAIState();   // AI controls: purple, and greyed out until an AI service is set up

    boost::signals2::connection mEngineConnection;
    boost::signals2::connection mLooksConnection;
    LLScrollListCtrl* mLooksList = nullptr;
    std::string       mLooksPid;                    // character shown on the Looks tab

    class LLScrollContainer* mContentScroll = nullptr;   // the whole window scrolls when short
    LLPanel*          mContentPanel = nullptr;
    void              fitContent();
    void              keepOnScreen();
    void              fitBuilderFields();

    std::string       mAppPid;                      // character shown on the Application tab
    std::string       mAppLoadedPid;                // whose notes/answer are in the editors
    std::string       mAppFieldKey;                 // question selected in the checklist
    std::vector<std::string> mDiscordParts;         // Copy for Discord, part by part
    size_t            mDiscordNext = 0;
    std::vector<std::string> mPendingAIFields;      // Builder fields Claude filled, not saved yet

    LLComboBox*       mCharacterCombo = nullptr;
    LLTextBox*        mRegionText = nullptr;
    LLCheckBoxCtrl*   mTestModeCheck = nullptr;
    LLCheckBoxCtrl*   mRpHereCheck = nullptr;
    LLPanel*          mAlertPanel = nullptr;
    LLTextBox*        mAlertText = nullptr;
    LLTextBox*        mStatusText = nullptr;

    LLTextEditor*     mSceneLog = nullptr;
    LLTextBox*        mParticipantsText = nullptr;
    LLLayoutPanel*    mTestPanel = nullptr;

    LLScrollListCtrl* mOptionsList = nullptr;
    LLTextEditor*     mPostEditor = nullptr;
    LLScrollListCtrl* mRosterList = nullptr;
    LLTextBox*        mPostLen = nullptr;
    LLComboBox*       mSendMode = nullptr;
    std::vector<std::pair<S32, S32>> mOptionIndex;   // list row -> (display item, option)
    size_t            mShownDisplayCount = 0;
    S32               mLastAlertShown = 0;

    LLTextEditor*     mHighlightsLog = nullptr;
    LLComboBox*       mRecapCombo = nullptr;

    LLScrollListCtrl* mProfileList = nullptr;
    std::string       mEditPid;                     // profile shown in the Characters/Sources tabs

    LLScrollListCtrl* mSourceList = nullptr;
    LLTextEditor*     mSourceText = nullptr;
    std::string       mViewSid;                     // source loaded into the text box for editing

    LLTextBox*        mApiKeyStatus = nullptr;
    std::string       mBuilderPid;                  // character open in the Builder ("" = new)
    LLSD              mBuilderUndo;                 // sheet before Claude's last change
    std::string       mLocalStatus;
};
