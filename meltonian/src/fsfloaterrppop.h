/**
 * @file fsfloaterrppop.h
 * @brief Meltonian Viewer: a small pop-out window with RP Assist's Scene, Post and Highlights as tabs.
 *
 * RP Assist is a big window. This is a small one that follows the same scene, so you can watch
 * posts and write your own while still seeing the world. Registered as fs_rp_pop; open it with
 * the key "scene", "draft" or "highlights" to pick the tab.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Meltonian Viewer additions.
 * $/LicenseInfo$
 */

#ifndef FS_FLOATERRPPOP_H
#define FS_FLOATERRPPOP_H

#include "llfloater.h"

#include <boost/signals2.hpp>
#include <utility>
#include <vector>

class LLComboBox;
class LLTextBox;
class LLTextEditor;

class FSFloaterRPPop : public LLFloater
{
public:
    explicit FSFloaterRPPop(const LLSD& key);
    ~FSFloaterRPPop() override;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;
    void selectTab(const std::string& which);   // "scene", "draft" or "highlights"

private:
    void onEngineChanged(U32 what);
    void refreshScene();
    void refreshDraft();
    void refreshHighlights();
    void refreshStatus();
    void onOptionSelect();
    void updatePostLength();

    boost::signals2::connection   mEngineConnection;
    void openFull();

    class LLTabContainer*         mTabs = nullptr;
    LLTextEditor*                 mSceneLog = nullptr;
    LLTextBox*                    mSceneInfo = nullptr;    // who's in the scene
    LLTextEditor*                 mHlLog = nullptr;
    LLTextBox*                    mDraftInfo = nullptr;    // status line
    LLComboBox*                   mOptions = nullptr;      // draft options
    LLTextEditor*                 mPost = nullptr;
    LLTextBox*                    mPostLen = nullptr;
    std::vector<std::pair<S32, S32>> mOptionIndex;         // combo row -> (display item, option)
    size_t                        mShownDisplayCount = 0;
};

#endif // FS_FLOATERRPPOP_H
