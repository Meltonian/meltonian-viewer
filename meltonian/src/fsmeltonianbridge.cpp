/**
 * @file fsmeltonianbridge.cpp
 * @brief Meltonian MCP bridge: extra JSON-RPC commands and a local chat stream
 *        on top of the viewer's external-editor WebSocket server.
 *
 * Commands (via command.execute):
 *   viewer.agent.status     region, parcel, position, agent name
 *   viewer.nearby.avatars   avatars in range with names and distances
 *   viewer.chat.recent      buffered local chat (since_seq / limit)
 *   viewer.chat.send        say / whisper / shout on a channel (MeltonianBridgeAllowChatSend)
 *   viewer.chat.typing      show or clear the typing indicator
 *   viewer.chat.show        show a line in your own nearby chat only (nothing is sent)
 *
 * Notifications (to every authenticated connection):
 *   meltonian.chat          one per local chat line (MeltonianBridgeChatStream)
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fsmeltonianbridge.h"

#include "fscommon.h"
#include "fsnearbychathub.h"
#include "fsrpassist.h"
#include "llagent.h"
#include "llavatarname.h"
#include "llavatarnamecache.h"
#include "llchat.h"
#include "lldate.h"
#include "llfloaterimnearbychathandler.h"
#include "llnotificationmanager.h"
#include "llscripteditorws.h"
#include "llsdutil.h"
#include "llviewercontrol.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llviewerregion.h"
#include "llworld.h"

#include <algorithm>
#include <deque>

namespace
{
    constexpr size_t CHAT_BUFFER_SIZE = 500;
    constexpr F32    DEFAULT_AVATAR_RANGE = 96.f;

    std::deque<LLSD>            sChatBuffer;
    S32                         sChatSeq = 0;
    boost::signals2::connection sChatConnection;
    bool                        sQuietStart = false;

    bool settingOn(const char* name, bool fallback)
    {
        return gSavedSettings.controlExists(name) ? gSavedSettings.getBOOL(name) : fallback;
    }

    std::string chatTypeName(S32 type)
    {
        switch (type)
        {
            case CHAT_TYPE_WHISPER:   return "whisper";
            case CHAT_TYPE_NORMAL:    return "say";
            case CHAT_TYPE_SHOUT:     return "shout";
            case CHAT_TYPE_REGION:    return "region";
            case CHAT_TYPE_OWNER:     return "owner_say";
            case CHAT_TYPE_DIRECT:    return "region_say_to";
            case CHAT_TYPE_IM:        return "im";
            case CHAT_TYPE_IM_GROUP:  return "group_im";
            case CHAT_TYPE_RADAR:     return "radar";
            default:                  return "other";
        }
    }

    std::string chatSourceName(S32 source)
    {
        switch (source)
        {
            case CHAT_SOURCE_AGENT:  return "agent";
            case CHAT_SOURCE_OBJECT: return "object";
            case CHAT_SOURCE_SYSTEM: return "system";
            default:                 return "other";
        }
    }

    // Distance in metres from the agent to an avatar or object, or < 0 if unknown.
    F64 distanceTo(const LLUUID& id)
    {
        if (id.isNull())
        {
            return -1.0;
        }
        LLVector3d pos;
        if (LLWorld::getInstance()->getAvatar(id, pos))
        {
            return dist_vec(pos, gAgent.getPositionGlobal());
        }
        if (LLViewerObject* obj = gObjectList.findObject(id))
        {
            return dist_vec(obj->getPositionGlobal(), gAgent.getPositionGlobal());
        }
        return -1.0;
    }

    void onNearbyChat(const LLSD& chat)
    {
        const S32 type = chat["chat_type"].asInteger();
        if (type == CHAT_TYPE_DEBUG_MSG || type == CHAT_TYPE_START || type == CHAT_TYPE_STOP)
        {
            return; // script debug output already goes out as runtime.debug; typing is not chat
        }

        const LLUUID from_id = chat["from_id"].asUUID();

        LLSD entry;
        entry["seq"]     = ++sChatSeq;
        entry["time"]    = LLDate::now().asString();
        entry["from"]    = chat["from"];
        entry["from_id"] = from_id;
        entry["source"]  = chatSourceName(chat["source"].asInteger());
        entry["type"]    = chatTypeName(type);
        entry["emote"]   = chat["chat_style"].asInteger() == CHAT_STYLE_IRC;
        entry["text"]    = chat["message"];
        entry["is_self"] = from_id == gAgentID;
        const S32 source = chat["source"].asInteger();
        if (source == CHAT_SOURCE_AGENT)
        {
            LLAvatarName av_name;
            if (LLAvatarNameCache::get(from_id, &av_name))
            {
                entry["display_name"] = av_name.getDisplayName();
                entry["user_name"]    = av_name.getUserName();
            }
        }
        else if (source == CHAT_SOURCE_OBJECT)
        {
            // e.g. an RP titler/chatter you wear, speaking under your character's name
            if (LLViewerObject* obj = gObjectList.findObject(from_id))
            {
                entry["owned_by_self"] = obj->permYouOwner();
            }
        }
        const F64 dist   = distanceTo(from_id);
        if (dist >= 0.0)
        {
            entry["distance"] = ll_round((F32)dist, 0.1f);
        }

        sChatBuffer.push_back(entry);
        while (sChatBuffer.size() > CHAT_BUFFER_SIZE)
        {
            sChatBuffer.pop_front();
        }

        if (settingOn("MeltonianBridgeChatStream", true))
        {
            if (LLScriptEditorWSServer::ptr_t server = LLScriptEditorWSServer::getServer())
            {
                server->notifyAllClients("meltonian.chat", entry);
            }
        }
    }

    LLSD agentStatus()
    {
        LLSD out;
        out["agent_id"] = gAgentID;
        LLAvatarName av_name;
        if (LLAvatarNameCache::get(gAgentID, &av_name))
        {
            out["display_name"] = av_name.getDisplayName();
            out["user_name"]    = av_name.getUserName();
        }
        if (LLViewerRegion* region = gAgent.getRegion())
        {
            out["region"] = region->getName();
        }
        out["parcel"] = LLViewerParcelMgr::getInstance()->getAgentParcelName();
        const LLVector3& local = gAgent.getPositionAgent();
        out["position"] = llsd::array((F64)ll_round(local.mV[VX], 0.1f),
                                      (F64)ll_round(local.mV[VY], 0.1f),
                                      (F64)ll_round(local.mV[VZ], 0.1f));
        const LLVector3d& global = gAgent.getPositionGlobal();
        out["global_position"] = llsd::array(global.mdV[VX], global.mdV[VY], global.mdV[VZ]);
        out["sitting"] = gAgent.isSitting();
        out["chat_seq"] = sChatSeq;
        return out;
    }

    LLSD nearbyAvatars(const LLSD& p)
    {
        F32 range = p.has("range") ? (F32)p["range"].asReal() : DEFAULT_AVATAR_RANGE;
        range = llclamp(range, 1.f, 4096.f);

        uuid_vec_t ids;
        std::vector<LLVector3d> positions;
        LLWorld::getInstance()->getAvatars(&ids, &positions, gAgent.getPositionGlobal(), range);

        LLSD list(LLSD::emptyArray());
        for (size_t i = 0; i < ids.size(); ++i)
        {
            if (ids[i] == gAgentID)
            {
                continue;
            }
            LLSD av;
            av["id"]       = ids[i];
            av["distance"] = ll_round((F32)dist_vec(positions[i], gAgent.getPositionGlobal()), 0.1f);
            LLAvatarName av_name;
            if (LLAvatarNameCache::get(ids[i], &av_name)) // false while the name is still being fetched
            {
                av["display_name"] = av_name.getDisplayName();
                av["user_name"]    = av_name.getUserName();
            }
            list.append(av);
        }

        LLSD out;
        out["range"]   = range;
        out["count"]   = (S32)list.size();
        out["avatars"] = list;
        return out;
    }

    LLSD recentChat(const LLSD& p)
    {
        const S32 since = p.has("since_seq") ? p["since_seq"].asInteger() : 0;
        S32 limit = p.has("limit") ? p["limit"].asInteger() : 50;
        limit = llclamp(limit, 1, (S32)CHAT_BUFFER_SIZE);

        LLSD lines(LLSD::emptyArray());
        for (const LLSD& entry : sChatBuffer)
        {
            if (entry["seq"].asInteger() > since)
            {
                lines.append(entry);
            }
        }
        // keep only the newest `limit`
        LLSD trimmed(LLSD::emptyArray());
        const S32 start = std::max(0, (S32)lines.size() - limit);
        for (S32 i = start; i < (S32)lines.size(); ++i)
        {
            trimmed.append(lines[i]);
        }

        LLSD out;
        out["last_seq"] = sChatSeq;
        out["lines"]    = trimmed;
        return out;
    }

    LLSD sendChat(const LLSD& p)
    {
        if (!settingOn("MeltonianBridgeAllowChatSend", true))
        {
            throw LLJSONRPCConnection::ForbiddenError("Chat sending is disabled (MeltonianBridgeAllowChatSend)");
        }

        const std::string text = p["text"].asString();
        if (text.empty())
        {
            throw LLJSONRPCConnection::InvalidParams("text is required");
        }

        const S32 channel = p.has("channel") ? p["channel"].asInteger() : 0;
        if (channel == CHAT_CHANNEL_DEBUG)
        {
            throw LLJSONRPCConnection::InvalidParams("the debug channel is not allowed");
        }

        const std::string volume = p.has("volume") ? p["volume"].asString() : "say";
        EChatType type = CHAT_TYPE_NORMAL;
        if (volume == "whisper")
        {
            type = CHAT_TYPE_WHISPER;
        }
        else if (volume == "shout")
        {
            type = CHAT_TYPE_SHOUT;
        }
        else if (volume != "say")
        {
            throw LLJSONRPCConnection::InvalidParams("volume must be say, whisper or shout");
        }

        const bool animate = channel == 0 && (p.has("animate") ? p["animate"].asBoolean() : true);

        // Goes through the same path as the chat bar (RLVa restrictions and message splitting
        // apply), minus gesture triggers and chat-bar shortcuts.
        const LLWString wtext = utf8str_to_wstring(text);
        FSNearbyChat::sendChatFromViewer(wtext, wtext, type, animate, channel);
        gAgent.stopTyping();

        LLSD out;
        out["sent"]    = true;
        out["channel"] = channel;
        out["volume"]  = volume;
        out["bytes"]   = (S32)text.size();
        return out;
    }

    LLSD setTyping(const LLSD& p)
    {
        const bool on = p.has("on") ? p["on"].asBoolean() : true;
        if (on)
        {
            gAgent.startTyping();
        }
        else
        {
            gAgent.stopTyping();
        }
        LLSD out;
        out["typing"] = on;
        return out;
    }

    LLSD showLocal(const LLSD& p)
    {
        const std::string text = p["text"].asString();
        if (text.empty())
        {
            throw LLJSONRPCConnection::InvalidParams("text is required");
        }
        FSCommon::report_to_nearby_chat(text);
        LLSD out;
        out["shown"] = true;
        return out;
    }

    LLSD param(const char* type, bool required, const char* description)
    {
        return LLSDMap("type", type)("required", required)("description", description);
    }
}

namespace FSMeltonianBridge
{
    void registerCommands(LLScriptEditorWSServer& server)
    {
        server.registerExtensionCommand("viewer.agent.status",
            "Agent region, parcel, position and name",
            LLSD::emptyMap(),
            [](U32, const LLSD&) -> LLSD { return agentStatus(); });

        server.registerExtensionCommand("viewer.nearby.avatars",
            "Avatars within range (metres, default 96) with names and distances",
            LLSDMap("range", param("number", false, "Search radius in metres")),
            [](U32, const LLSD& p) -> LLSD { return nearbyAvatars(p); });

        server.registerExtensionCommand("viewer.chat.recent",
            "Buffered local chat lines (newest last)",
            LLSDMap("since_seq", param("integer", false, "Only lines after this sequence number"))
                   ("limit", param("integer", false, "Maximum lines (default 50)")),
            [](U32, const LLSD& p) -> LLSD { return recentChat(p); });

        server.registerExtensionCommand("viewer.chat.send",
            "Send local chat as the agent",
            LLSDMap("text", param("string", true, "Message; start with /me for an emote"))
                   ("channel", param("integer", false, "Chat channel (default 0)"))
                   ("volume", param("string", false, "say, whisper or shout (default say)"))
                   ("animate", param("boolean", false, "Play the talk animation (default true)")),
            [](U32, const LLSD& p) -> LLSD { return sendChat(p); });

        server.registerExtensionCommand("viewer.chat.typing",
            "Show or clear the agent's typing indicator",
            LLSDMap("on", param("boolean", false, "true to start, false to stop (default true)")),
            [](U32, const LLSD& p) -> LLSD { return setTyping(p); });

        server.registerExtensionCommand("viewer.rp.characters",
            "RP Assist characters: id, label, name, regions, draft, doc_url",
            LLSD::emptyMap(),
            [](U32, const LLSD&) -> LLSD
        {
            LLSD list(LLSD::emptyArray());
            for (const LLSD& p : FSRPAssist::instance().listProfiles())
            {
                LLSD c;
                c["id"] = p["id"];
                c["label"] = p["label"];
                c["character_name"] = p["character_name"];
                c["regions"] = p["regions"];
                c["draft"] = p["draft"].asBoolean();
                c["test"] = p["temp"].asBoolean();
                c["doc_url"] = p["doc_url"].asString();
                list.append(c);
            }
            return LLSD().with("characters", list);
        });

        server.registerExtensionCommand("viewer.rp.character",
            "One RP Assist character's sheet, as fields and as readable text",
            LLSDMap("id", param("string", true, "Character id from viewer.rp.characters")),
            [](U32, const LLSD& p) -> LLSD
        {
            const std::string id = p["id"].asString();
            LLSD prof = FSRPAssist::instance().getProfile(id);
            if (!prof.isMap()) throw LLJSONRPCConnection::InvalidParams("character not found");
            const LLSD sheet = FSRPAssist::instance().sheetFor(id);
            LLSD out;
            out["id"] = id;
            out["label"] = prof["label"];
            out["sheet"] = sheet;
            out["text"] = FSRPAssist::formatSheet(sheet);
            out["doc_url"] = prof["doc_url"].asString();
            return out;
        });

        server.registerExtensionCommand("viewer.rp.set_doc_url",
            "Remember the Google Doc a character's sheet was saved to (shows an Open doc button)",
            LLSDMap("id", param("string", true, "Character id"))("url", param("string", true, "Document URL")),
            [](U32, const LLSD& p) -> LLSD
        {
            try
            {
                FSRPAssist::instance().setDocUrl(p["id"].asString(), p["url"].asString());
            }
            catch (const std::exception& e)
            {
                throw LLJSONRPCConnection::InvalidParams(e.what());
            }
            return LLSD().with("saved", true);
        });

        server.registerExtensionCommand("viewer.chat.show",
            "Show a line in your own nearby chat only; nothing is sent to the region",
            LLSDMap("text", param("string", true, "Text to show")),
            [](U32, const LLSD& p) -> LLSD { return showLocal(p); });
    }

    void onLoginComplete()
    {
        if (!sChatConnection.connected())
        {
            auto handler = LLNotificationsUI::LLNotificationManager::instance().getChatHandler();
            if (handler)
            {
                sChatConnection = handler->addNewChatCallback(&onNearbyChat);
            }
        }

        FSRPAssist::instance().init();   // RP Assist window: scene tracking starts at login

        if (settingOn("MeltonianBridgeAutoStart", true) && LLScriptEditorWSServer::isEnabled())
        {
            sQuietStart = true;
            LLScriptEditorWSServer::ensureServerRunning();
            sQuietStart = false;
        }
    }

    bool quietServerStart()
    {
        return sQuietStart;
    }

    bool exploreWithoutIDE()
    {
        return settingOn("MeltonianBridgeExploreWithoutIDE", true);
    }
}
