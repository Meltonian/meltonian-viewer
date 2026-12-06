/**
 * @file fsmeltonianbridge.h
 * @brief Meltonian MCP bridge: extra JSON-RPC commands and a local chat stream
 *        on top of the viewer's external-editor WebSocket server.
 *
 * Kept in its own file so upstream Firestorm merges touch as little as possible.
 * Hooks into upstream code:
 *   - llscripteditorws.cpp: LLScriptEditorWSServer constructor calls registerCommands()
 *   - llstartup.cpp:        STATE_STARTED calls onLoginComplete()
 *   - llpanelcontents.cpp:  Explore in IDE uses exploreWithoutIDE()
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#pragma once

class LLScriptEditorWSServer;

namespace FSMeltonianBridge
{
    // Register viewer.agent.*, viewer.nearby.*, viewer.chat.* commands on a server instance.
    void registerCommands(LLScriptEditorWSServer& server);

    // Called once the agent is fully logged in: starts the WebSocket server
    // (MeltonianBridgeAutoStart) and connects the local chat stream.
    void onLoginComplete();

    // True when "Explore in IDE" should publish to connected clients instead of
    // launching VS Code (MeltonianBridgeExploreWithoutIDE).
    bool exploreWithoutIDE();

    // True while the login auto-start runs, so the "server started" toast is skipped.
    bool quietServerStart();
}
