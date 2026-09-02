/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "BattleGroundTactics.h"
#include "Chat.h"
#include "GuildTaskMgr.h"
#include "PerfMonitor.h"
#include "PlayerbotTelemetry.h"
#include "PlayerbotMgr.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptMgr.h"
#include "StringFormat.h"

using namespace Acore::ChatCommands;

class playerbots_commandscript : public CommandScript
{
public:
    playerbots_commandscript() : CommandScript("playerbots_commandscript") {}

    ChatCommandTable GetCommands() const override
    {
        static ChatCommandTable playerbotsDebugCommandTable = {
            {"bg", HandleDebugBGCommand, SEC_GAMEMASTER, Console::Yes},
        };

        static ChatCommandTable playerbotsAccountCommandTable = {
            {"setKey", HandleSetSecurityKeyCommand, SEC_PLAYER, Console::No},
            {"link", HandleLinkAccountCommand, SEC_PLAYER, Console::No},
            {"linkedAccounts", HandleViewLinkedAccountsCommand, SEC_PLAYER, Console::No},
            {"unlink", HandleUnlinkAccountCommand, SEC_PLAYER, Console::No},
        };

        static ChatCommandTable playerbotsCommandTable = {
            {"bot", HandlePlayerbotCommand, SEC_PLAYER, Console::No},
            {"gtask", HandleGuildTaskCommand, SEC_GAMEMASTER, Console::Yes},
            {"pmon", HandlePerfMonCommand, SEC_GAMEMASTER, Console::Yes},
            {"rndbot", HandleRandomPlayerbotCommand, SEC_GAMEMASTER, Console::Yes},
            {"telemetry", HandleTelemetryCommand, SEC_GAMEMASTER, Console::Yes},
            {"debug", playerbotsDebugCommandTable},
            {"account", playerbotsAccountCommandTable},
        };

        static ChatCommandTable commandTable = {
            {"playerbots", playerbotsCommandTable},
        };

        return commandTable;
    }

    static bool HandlePlayerbotCommand(ChatHandler* handler, char const* args)
    {
        return PlayerbotMgr::HandlePlayerbotMgrCommand(handler, args);
    }

    static bool HandleRandomPlayerbotCommand(ChatHandler* handler, char const* args)
    {
        return RandomPlayerbotMgr::HandlePlayerbotConsoleCommand(handler, args);
    }

    static bool HandleGuildTaskCommand(ChatHandler* handler, char const* args)
    {
        return GuildTaskMgr::HandleConsoleCommand(handler, args);
    }

    static bool HandlePerfMonCommand(ChatHandler* /*handler*/, char const* args)
    {
        if (!strcmp(args, "reset"))
        {
            sPerfMonitor.Reset();
            return true;
        }

        if (!strcmp(args, "tick"))
        {
            sPerfMonitor.PrintStats(true, false);
            return true;
        }

        if (!strcmp(args, "stack"))
        {
            sPerfMonitor.PrintStats(false, true);
            return true;
        }

        if (!strcmp(args, "toggle"))
        {
            sPlayerbotAIConfig.perfMonEnabled = !sPlayerbotAIConfig.perfMonEnabled;
            if (sPlayerbotAIConfig.perfMonEnabled)
                LOG_INFO("playerbots", "Performance monitor enabled");
            else
                LOG_INFO("playerbots", "Performance monitor disabled");
            return true;
        }

        sPerfMonitor.PrintStats();
        return true;
    }

    static bool HandleTelemetryCommand(ChatHandler* handler, char const* /*args*/)
    {
        PlayerbotTelemetrySnapshot snapshot = sPlayerbotTelemetry.CaptureSnapshot();
        sPlayerbotTelemetry.LogSnapshot(snapshot);

        handler->SendSysMessage(Acore::StringFormat(
            "Telemetry schema {}, run {}, sample {}, {} ms since the last periodic boundary.",
            snapshot.schemaVersion, snapshot.runId, snapshot.sequence, snapshot.intervalMs));
        handler->SendSysMessage(Acore::StringFormat(
            "Playerbots: {} online ({:+}), {} active ({:+}) across {}/{} maps and {}/{} zones; {} moving, {} in "
            "combat, {} dead.",
            snapshot.botsOnline, snapshot.botsOnlineDelta, snapshot.botsActive, snapshot.botsActiveDelta,
            snapshot.activeBotMapCount, snapshot.botMapCount, snapshot.activeBotZoneCount, snapshot.botZoneCount,
            snapshot.botsMoving, snapshot.botsInCombat, snapshot.botsDead));
        handler->SendSysMessage(Acore::StringFormat(
            "SmartScale: {} using {}={} ms (floor/ceiling {}/{} ms), activity {}% -> {}% (minimum {}%); "
            "{}/{} bots eligible, expected rotation/effective/suppressed = {}/{}/{}.",
            snapshot.smartScaleState, snapshot.smartScaleMetric, snapshot.smartScaleObservedMs,
            snapshot.smartScaleFloorMs, snapshot.smartScaleCeilingMs, snapshot.activityTargetPercent,
            snapshot.smartScaleEffectivePercent, snapshot.smartScaleMinimumPercent,
            snapshot.smartScaleEligibleBots, snapshot.botsWithAI, snapshot.activityRotationTargetCount,
            snapshot.activityEffectiveTargetCount, snapshot.activitySuppressedTargetCount));
        handler->SendSysMessage(Acore::StringFormat(
            "World tick ({} samples): last/mean/p50/p95/p99/max = {}/{}/{}/{}/{}/{} ms; interval max = {} ms; "
            ">50/>100/>500/>1000 ms = {}/{}/{}/{}.",
            snapshot.tickDatasetSize, snapshot.tickLastMs, snapshot.tickMeanMs, snapshot.tickP50Ms,
            snapshot.tickP95Ms, snapshot.tickP99Ms, snapshot.tickWindowMaxMs, snapshot.tickIntervalMaxMs,
            snapshot.tickIntervalOver50Ms, snapshot.tickIntervalOver100Ms, snapshot.tickIntervalOver500Ms,
            snapshot.tickIntervalOver1000Ms));
        handler->SendSysMessage(Acore::StringFormat(
            "World queue: {}/{} current/capacity, {} interval high-water, {} ms oldest, {}/{} ms interval "
            "wait average/max; queued +{}, processed +{}, failed +{}, skipped +{}, dropped +{}.",
            snapshot.queueCurrent, snapshot.queueCapacity, snapshot.queueIntervalHighWater, snapshot.queueOldestMs,
            snapshot.queueIntervalWaitAverageMs, snapshot.queueIntervalWaitMaxMs,
            snapshot.queueOperationsQueuedDelta, snapshot.queueOperationsProcessedDelta,
            snapshot.queueOperationsFailedDelta, snapshot.queueOperationsSkippedDelta,
            snapshot.queueOperationsDroppedDelta));

        for (PlayerbotQueueOperationTelemetry const& operation : snapshot.queueOperations)
        {
            handler->SendSysMessage(Acore::StringFormat(
                "Queue {}: {} current, {} interval high-water; queued +{}, processed +{}, failed +{}, skipped "
                "+{}, dropped +{}; interval wait avg/max {}/{} ms; interval execution avg/max {}/{} ms.",
                operation.name, operation.currentQueued, operation.queueIntervalHighWater, operation.queuedDelta,
                operation.processedDelta, operation.failedDelta, operation.skippedDelta, operation.droppedDelta,
                operation.queueIntervalWaitAverageMs, operation.queueIntervalWaitMaxMs,
                operation.executionIntervalAverageMs, operation.executionIntervalMaxMs));
        }

        return true;
    }

    static bool HandleDebugBGCommand(ChatHandler* handler, char const* args)
    {
        return BGTactics::HandleConsoleCommand(handler, args);
    }

    static bool HandleSetSecurityKeyCommand(ChatHandler* handler, char const* args)
    {
        if (!args || !*args)
        {
            handler->PSendSysMessage("Usage: .playerbots account setKey <securityKey>");
            return false;
        }

        Player* player = handler->GetSession()->GetPlayer();
        std::string key = args;

        PlayerbotMgr* mgr = PlayerbotsMgr::instance().GetPlayerbotMgr(player);
        if (mgr)
        {
            mgr->HandleSetSecurityKeyCommand(player, key);
            return true;
        }
        else
        {
            handler->PSendSysMessage("PlayerbotMgr instance not found.");
            return false;
        }
    }

    static bool HandleLinkAccountCommand(ChatHandler* handler, char const* args)
    {
        if (!args || !*args)
            return false;

        char* accountName = strtok((char*)args, " ");
        char* key = strtok(nullptr, " ");

        if (!accountName || !key)
        {
            handler->PSendSysMessage("Usage: .playerbots account link <accountName> <securityKey>");
            return false;
        }

        Player* player = handler->GetSession()->GetPlayer();

        PlayerbotMgr* mgr = PlayerbotsMgr::instance().GetPlayerbotMgr(player);
        if (mgr)
        {
            mgr->HandleLinkAccountCommand(player, accountName, key);
            return true;
        }
        else
        {
            handler->PSendSysMessage("PlayerbotMgr instance not found.");
            return false;
        }
    }

    static bool HandleViewLinkedAccountsCommand(ChatHandler* handler, char const* /*args*/)
    {
        Player* player = handler->GetSession()->GetPlayer();

        PlayerbotMgr* mgr = PlayerbotsMgr::instance().GetPlayerbotMgr(player);
        if (mgr)
        {
            mgr->HandleViewLinkedAccountsCommand(player);
            return true;
        }
        else
        {
            handler->PSendSysMessage("PlayerbotMgr instance not found.");
            return false;
        }
    }

    static bool HandleUnlinkAccountCommand(ChatHandler* handler, char const* args)
    {
        if (!args || !*args)
            return false;

        char* accountName = strtok((char*)args, " ");
        if (!accountName)
        {
            handler->PSendSysMessage("Usage: .playerbots account unlink <accountName>");
            return false;
        }

        Player* player = handler->GetSession()->GetPlayer();

        PlayerbotMgr* mgr = PlayerbotsMgr::instance().GetPlayerbotMgr(player);
        if (mgr)
        {
            mgr->HandleUnlinkAccountCommand(player, accountName);
            return true;
        }
        else
        {
            handler->PSendSysMessage("PlayerbotMgr instance not found.");
            return false;
        }
    }
};

void AddPlayerbotsCommandscripts() { new playerbots_commandscript(); }
