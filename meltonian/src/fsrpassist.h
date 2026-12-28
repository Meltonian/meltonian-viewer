/**
 * @file fsrpassist.h
 * @brief RP Assist inside the viewer: scene tracking, turn alerts, drafting with
 *        Claude, character profiles, test mode and highlights.
 *
 * Native port of the RP Assist server (rpserver.py). Everything runs on the main
 * thread; Claude and web requests run as coroutines. Data lives on this PC in
 * <user_settings>/rpassist/ (profiles are the same JSON format the server used,
 * so server profiles can be imported as-is). The Anthropic API key is kept in
 * the viewer's encrypted protected-data store.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#pragma once

#include "llsingleton.h"
#include "llsd.h"
#include "lluuid.h"
#include "v4color.h"

#include <boost/signals2.hpp>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <string>
#include <vector>

class FSRPAssistTimer;
class LLChat;
class LLUIColor;
class LLUICtrl;

class FSRPAssist : public LLSingleton<FSRPAssist>
{
    LLSINGLETON(FSRPAssist);
    ~FSRPAssist();

public:
    struct Entry
    {
        S32         seq = 0;
        F64         ts = 0.0;
        std::string speaker;
        std::string text;
        bool        emote = false;
        bool        ooc = false;
        bool        me = false;
        bool        obj = false;
        LLUUID      agent;      // the avatar behind the post (wearer, for a titler)
    };

    struct Alert
    {
        S32         id = 0;     // 0 = no alert
        std::string reason;
        std::string speaker;
        std::string time;
    };

    struct Option
    {
        std::string label;
        std::string text;
    };

    struct DisplayItem
    {
        bool                user = false;
        std::string         text;       // user turns
        std::vector<Option> options;    // assistant turns
    };

    // One person in the current scene, for the roster. Sorted with whoever posted longest ago first,
    // which in a round-robin scene is the posting order: the first row is up next.
    struct RosterRow
    {
        std::string name;
        LLUUID      agent;
        F64         last_post = 0.0;
        S32         posts = 0;
        bool        me = false;
        bool        posted_since = false;   // has posted since your last post
        bool        typing = false;
        bool        next = false;
    };

    struct Highlight
    {
        S32                      id = 0;
        std::string              speaker;
        std::string              time;
        std::vector<std::string> bullets;
        bool                     for_you = false;
        bool                     recap = false;
    };

    enum EChange : U32
    {
        CHANGED_SCENE      = 1 << 0,
        CHANGED_DRAFT      = 1 << 1,
        CHANGED_ALERT      = 1 << 2,
        CHANGED_PROFILES   = 1 << 3,
        CHANGED_HIGHLIGHTS = 1 << 4,
        CHANGED_STATUS     = 1 << 5,
        CHANGED_ROSTER     = 1 << 6,
        CHANGED_ALL        = 0xFFFFFFFF
    };
    typedef boost::signals2::signal<void(U32)> changed_signal_t;
    boost::signals2::connection setChangedCallback(const changed_signal_t::slot_type& cb) { return mChangedSignal.connect(cb); }

    typedef std::function<void(bool ok, const std::string& message)> result_cb_t;

    // Called once logged in (from FSMeltonianBridge::onLoginComplete).
    void init();

    // ---- scene
    std::vector<const Entry*> windowEntries() const;
    std::set<std::string>     activeParticipants(F64 now) const;
    const std::set<std::string>& postedSince() const { return mPostedSince; }
    bool                      hasPosted() const { return mHasMyPost; }
    const Alert&              alert() const { return mAlert; }
    // Where the current character is named in a post (full name, first name or an alias): byte ranges
    // [start, end) in text, in order. Empty when there's no character or no mention.
    std::vector<std::pair<size_t, size_t>> mentionSpans(const std::string& text) const;
    void                      ackAlert();
    void                      newScene();
    const std::string&        region() const { return mRegion; }
    static std::string        formatEntry(const Entry& e, bool with_time = true);
    // Plain-text log of the current scene; throws std::runtime_error on failure.
    void                      exportScene(const std::string& path, bool include_ooc) const;
    // Stable per-speaker colour, shared by the RP Assist window and nearby chat.
    static LLColor4           speakerColor(const std::string& name);
    // Nearby chat hook (LLViewerChat::getChatColor): colour RP speakers while a character is active.
    static void               colorizeChat(const LLChat& chat, LLUIColor& color);
    std::string               transcript(S32 since_seq = 0) const;
    std::vector<RosterRow>    roster() const;

    // ---- post length
    // How a chat-bar line (or an RP Assist post) will go out: its size in bytes, how many chat lines it
    // becomes, and the per-line limit. /4, /3 and /5 lines are counted as the titler will send them.
    static void               lengthInfo(const std::string& text, S32& bytes, S32& parts, S32& limit);
    // Chat bar hook (FSNearbyChat::handleChatBarKeystroke): keeps a small length counter on the bar.
    static void               onChatBarKeystroke(LLUICtrl* source);

    // ---- RP on/off for the current region
    // On by default in regions listed on a character; off elsewhere. Your choice is remembered per region.
    bool                      rpActive() const { return mRpActive; }
    void                      setRpHere(bool on);

    // ---- characters
    LLSD                      currentProfile() const { return mProfile; }  // undefined when none
    const std::string&        manualProfileId() const { return mManualPid; }
    void                      selectProfile(const std::string& pid);       // "" = by region
    std::vector<LLSD>         listProfiles() const;
    LLSD                      getProfile(const std::string& pid) const;
    LLSD                      saveProfile(const LLSD& fields);              // returns the saved profile
    void                      deleteProfile(const std::string& pid);
    // A throwaway character for the current region, selected and with RP on, for trying things out.
    // Reuses this region's test character if there is one. Returns it (undefined if no region yet).
    LLSD                      createTestCharacter(const std::string& name);
    S32                       importProfiles(const std::vector<std::string>& paths, std::string& report);

    void addSourceUrl(const std::string& pid, const std::string& url, const std::string& title, result_cb_t cb);
    void addSourceText(const std::string& pid, const std::string& title, const std::string& text);
    void addSourceFile(const std::string& pid, const std::string& path);  // throws std::runtime_error
    void refreshSource(const std::string& pid, const std::string& sid, result_cb_t cb);
    void updateSourceText(const std::string& pid, const std::string& sid, const std::string& text);
    void removeSource(const std::string& pid, const std::string& sid);

    // ---- character builder
    // Sheet = LLSD map of the keys in sheetFields(). Stored on the profile as "sheet".
    static const std::vector<std::pair<std::string, std::string>>& sheetFields();   // key, heading
    static std::string        formatSheet(const LLSD& sheet);                         // readable text
    LLSD                      sheetFor(const std::string& pid) const;                 // a profile's sheet (or one built from its fields)
    bool                      builderBusy() const { return mBuilderBusy; }
    // Fill in / revise the sheet with Claude. lore_pid: a character whose sources give setting lore ("" = none).
    void                      developCharacter(const LLSD& sheet, const std::string& request, const std::string& lore_pid,
                                               std::function<void(bool ok, const LLSD& sheet, const std::string& message)> cb);
    // Save the sheet as a character. use_in_rp: also fill its RP fields (notes, style, titler, regions) and mark it ready.
    LLSD                      saveSheet(const std::string& pid, const LLSD& sheet, bool use_in_rp);
    std::string               exportSheet(const std::string& pid) const;              // writes a .txt, returns its path
    void                      setDocUrl(const std::string& pid, const std::string& url);

    // ---- character applications (see fsrpapplication.h). Stored on the profile as "app":
    // status, template, no_approval, submitted_where, submitted_when, admin_notes,
    // extra {key: answer}, images [{file, caption}], ai_fields {key: true}, versions [...]
    LLSD                      applicationFor(const std::string& pid) const;          // empty map when none
    void                      saveApplication(const std::string& pid, const LLSD& app);
    std::string               characterImageDir(const std::string& pid) const;       // created on demand

    // ---- looks (outfits from My Outfits; see fsrplooks.h)
    // Wear one of the current character's looks (replace) or add-ons (add), and remember it.
    bool                      wearLook(const std::string& outfit_folder_id, bool add_only);
    void                      setLookPrefs(const std::string& pid, const LLSD& prefs);   // outfit_tag, outfit_name, default_look

    // ---- drafting
    bool                      busy() const { return mBusy; }
    const std::string&        status() const { return mStatus; }
    const std::vector<DisplayItem>& display() const { return mDisplay; }
    void                      draft(const std::string& notes, const std::string& length);
    void                      refine(const std::string& message);
    void                      clearDrafts();
    // mode: "auto", "emote" or "say"
    void                      sendInWorld(const std::string& text, const std::string& mode);

    // ---- continuity check (optional AI)
    // Claude reads the post against the character sheet, notes, sources and the scene, and lists contradictions.
    void                      checkContinuity(const std::string& post, result_cb_t cb);
    bool                      continuityBusy() const { return mCheckBusy; }

    // ---- test mode
    bool                      testMode() const { return mTestMode; }
    void                      setTestMode(bool on);
    void                      testAddLine(const std::string& speaker, const std::string& text, bool me, bool emote);
    void                      partnerReply(const std::string& partners, const std::string& direction,
                                           const std::string& length, S32 count, bool opener = false);

    // ---- highlights
    const std::vector<std::string>& watchList() const { return mWatch; }
    void                      setWatchList(const std::string& names);
    void                      recap(const std::string& name);
    void                      clearHighlights();
    const std::deque<Highlight>& highlights() const { return mHighlights; }
    bool                      highlightsBusy() const { return mHlBusy || !mHlPending.empty(); }

    // ---- settings
    bool                      hasApiKey() const;
    bool                      apiKeyIsEmpty() const { return apiKey().empty(); }
    void                      setApiKey(const std::string& key);
    void                      clearApiKey();
    void                      testApiKey(result_cb_t cb);
    // AI service: "anthropic", "openai", "gemini", "openrouter" or "custom" (an OpenAI-compatible server)
    static std::string        provider();
    static std::string        providerLabel(const std::string& provider);
    static std::string        modelSettingFor(const std::string& provider);
    std::string               dataDir() const;
    static std::vector<std::string> lengthNames();

    // ---- RP chatter from the chat bar
    // "/4 text" emote as your RP Assist character, "/3 text" scene narration,
    // "/5 Name: text" speak as any named character. Said by RP titler v2.
    // Returns true when the text was handled (and must not be sent as normal chat).
    static bool               interceptChatBar(const std::string& text);
    const std::string&        lastNpcName() const { return mLastNpc; }

    // ---- internal (timer, chat)
    void                      onTick();
    void                      onNearbyChat(const LLSD& chat);

private:
    // scene
    void        resetScene();
    void        addEntry(const std::string& speaker, const std::string& message, F64 ts, bool me, bool obj,
                         const LLUUID& agent = LLUUID::null);
    void        evaluate(const Entry& e);
    void        raise(const std::string& reason, const Entry& e);
    void        maybeWatch(const Entry& e);
    void        setRegion(const std::string& region);
    void        refreshProfile();
    LLSD        profileForRegion(const std::string& region) const;
    bool        watched(const std::string& speaker) const;

    // persistence
    void        loadState();
    void        saveState() const;
    void        chatlogAppend(const Entry& e) const;
    void        chatlogPrune() const;
    void        chatlogRestore();
    std::string profilePath(const std::string& pid) const;
    void        writeProfile(const LLSD& p) const;

    // claude
    std::string apiKey() const;
    void        callOtherAI(const LLSD& system, const LLSD& messages, S32 max_tokens, result_cb_t done);
    void        callClaude(const LLSD& system, const LLSD& messages, S32 max_tokens, result_cb_t done);
    LLSD        dossierSystem(const LLSD& profile) const;
    LLSD        npcSystem(const LLSD& profile) const;
    void        startHighlight(const std::string& speaker, const std::vector<Entry>& entries, bool recap);
    void        runPartnerReply(const std::string& partners_csv, const std::string& direction,
                                const std::string& length, S32 count, bool opener, bool show_in_chat);

    // in-world
    bool        handleChatBar(const std::string& text);
    void        speakAs(const std::string& name, const std::string& body, bool allow_say);
    void        linkSay(const std::string& text) const;
    void        sayOnChannel(const std::string& text, S32 channel) const;
    void        syncTitler(bool force);
    bool        drafting() const;

    void        notify(U32 what) { mChangedSignal(what); }
    void        setStatus(const std::string& s) { mStatus = s; notify(CHANGED_STATUS); }

    changed_signal_t            mChangedSignal;
    boost::signals2::connection mChatConnection;
    std::unique_ptr<FSRPAssistTimer> mTimer;
    bool                        mInitialized = false;

    // scene
    std::deque<Entry>           mEntries;
    S32                         mSeq = 0;
    std::set<std::string>       mPostedSince;
    bool                        mHasMyPost = false;
    F64                         mLastMyPost = 0.0;
    bool                        mRoundAlerted = false;
    Alert                       mAlert;
    S32                         mAlertSeq = 0;
    bool                        mSuppress = false;
    F64                         mSceneStart = 0.0;
    std::string                 mRegion;
    std::vector<std::regex>     mOocRes;
    std::unique_ptr<std::regex> mAliasRe;

    // character
    LLSD                        mProfile;
    std::string                 mManualPid;
    bool                        mRpActive = false;
    std::set<std::string>       mRpOn;          // regions (lowercase) where you turned RP on
    std::set<std::string>       mRpOff;         // regions listed on a character where you turned it off

    // drafting
    LLSD                        mThread;        // Claude message history for the current draft
    std::vector<DisplayItem>    mDisplay;
    S32                         mDraftSeq = 0;
    bool                        mBusy = false;
    F64                         mLastDraftActivity = 0.0;
    std::string                 mStatus;

    // test
    bool                        mTestMode = false;
    std::string                 mTestPartners;
    bool                        mNpcRunning = false;
    bool                        mNpcAgain = false;

    bool                        mBuilderBusy = false;
    bool                        mCheckBusy = false;
    std::set<LLUUID>            mTypingNow;     // scene members typing at the last roster check
    F64                         mLastRosterTick = 0.0;

    // highlights
    struct Pending { std::vector<S32> seqs; F64 due = 0.0; };
    std::vector<std::string>    mWatch;
    std::map<std::string, Pending> mHlPending;
    bool                        mHlBusy = false;
    std::deque<Highlight>       mHighlights;
    S32                         mHlSeq = 0;

    // in-world sends waiting for the titler's echo
    struct PendingSend { std::string text; F64 sent = 0.0; };
    std::vector<PendingSend>    mPendingSends;
    std::string                 mTitlerSync;
    F64                         mTitlerSent = 0.0;
    bool                        mTyping = false;
    F64                         mTypingSent = 0.0;
    F64                         mLastRegionCheck = 0.0;
    std::string                 mLastNpc;       // last name used on the NPC channel
};
