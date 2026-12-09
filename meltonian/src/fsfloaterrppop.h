/**
 * @file fsfloaterrppop.h
 * @brief Meltonian Viewer: small pop-out windows for RP Assist's Scene, Draft and Highlights.
 *
 * RP Assist is a big window. These are small, separately sized and placed windows that follow
 * the same scene, so you can watch posts and write your own while still seeing the world.
 * One class, three registrations: fs_rp_pop_scene, fs_rp_pop_draft, fs_rp_pop_highlights.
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

private:
    enum EMode { MODE_SCENE, MODE_DRAFT, MODE_HIGHLIGHTS };

    void onEngineChanged(U32 what);
    void refreshScene();
    void refreshDraft();
    void refreshHighlights();
    void refreshStatus();
    void onOptionSelect();
    void updatePostLength();

    EMode                         mMode = MODE_SCENE;
    boost::signals2::connection   mEngineConnection;
    LLTextEditor*                 mLog = nullptr;          // scene or highlights
    LLTextBox*                    mInfo = nullptr;         // who's in the scene / status
    LLComboBox*                   mOptions = nullptr;      // draft options
    LLTextEditor*                 mPost = nullptr;
    LLTextBox*                    mPostLen = nullptr;
    std::vector<std::pair<S32, S32>> mOptionIndex;         // combo row -> (display item, option)
    size_t                        mShownDisplayCount = 0;
};

#endif // FS_FLOATERRPPOP_H
