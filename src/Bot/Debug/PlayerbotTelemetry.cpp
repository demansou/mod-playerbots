/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PlayerbotTelemetry.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <string>

#include "GameTime.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotMgr.h"
#include "PlayerbotSmartScale.h"
#include "PlayerbotWorldThreadProcessor.h"
#include "RandomPlayerbotMgr.h"
#include "UpdateTime.h"

namespace
{
void CountLocation(uint32 id, std::map<uint32, uint32>& counts, uint32& busiestId, uint32& busiestCount)
{
    uint32 count = ++counts[id];
    if (count > busiestCount || (count == busiestCount && id < busiestId))
    {
        busiestId = id;
        busiestCount = count;
    }
}

uint64 CounterDelta(uint64 current, uint64 previous)
{
    return current >= previous ? current - previous : current;
}

int32 CountDelta(uint32 current, uint32 previous)
{
    return static_cast<int32>(current) - static_cast<int32>(previous);
}

uint32 AverageInterval(uint64 total, uint64 samples)
{
    return samples ? static_cast<uint32>(total / samples) : 0;
}

uint64 GetEpochMilliseconds()
{
    return static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}
}

void PlayerbotTelemetry::Update(uint32 diff)
{
    if (!sPlayerbotAIConfig.enabled)
    {
        _intervalElapsedMs = 0;
        return;
    }

    _intervalElapsedMs += diff;
    _intervalTickMaxMs = std::max(_intervalTickMaxMs, diff);
    if (diff > 50)
        _intervalTicksOver50Ms++;
    if (diff > 100)
        _intervalTicksOver100Ms++;
    if (diff > 500)
        _intervalTicksOver500Ms++;
    if (diff > 1000)
        _intervalTicksOver1000Ms++;

    if (!sPlayerbotAIConfig.telemetryInterval)
        return;

    uint64 intervalMs = static_cast<uint64>(sPlayerbotAIConfig.telemetryInterval) * 1000;
    if (_intervalElapsedMs < intervalMs)
        return;

    PlayerbotTelemetrySnapshot snapshot = CaptureSnapshot(true);
    LogSnapshot(snapshot);
}

PlayerbotTelemetrySnapshot PlayerbotTelemetry::CaptureSnapshot(bool closeInterval)
{
    PlayerbotTelemetrySnapshot snapshot;
    if (!_runId)
        _runId = static_cast<uint64>(GameTime::GetStartTime().count());

    snapshot.runId = _runId;
    snapshot.sequence = ++_sequence;
    snapshot.capturedEpochMs = GetEpochMilliseconds();
    snapshot.intervalMs = _intervalElapsedMs;
    snapshot.intervalComplete = closeInterval;
    snapshot.realPlayers = static_cast<uint32>(sRandomPlayerbotMgr.GetPlayers().size());

    PlayerBotMap bots = sRandomPlayerbotMgr.GetAllBots();
    snapshot.botsOnline = static_cast<uint32>(bots.size());
    snapshot.botsOnlineDelta = CountDelta(snapshot.botsOnline, _previousBotsOnline);

    std::map<uint32, uint32> mapCounts;
    std::map<uint32, uint32> zoneCounts;
    std::set<uint32> activeMaps;
    std::set<uint32> activeZones;

    for (auto const& botEntry : bots)
    {
        Player* bot = botEntry.second;
        if (!bot)
            continue;

        CountLocation(bot->GetMapId(), mapCounts, snapshot.busiestMapId, snapshot.busiestMapBots);
        CountLocation(bot->GetZoneId(), zoneCounts, snapshot.busiestZoneId, snapshot.busiestZoneBots);

        if (bot->isMoving())
            snapshot.botsMoving++;
        if (bot->IsInCombat())
            snapshot.botsInCombat++;
        if (bot->isDead())
            snapshot.botsDead++;

        PlayerbotAI* botAI = PlayerbotsMgr::instance().GetPlayerbotAI(bot);
        if (!botAI)
        {
            snapshot.botsMissingAI++;
            continue;
        }

        snapshot.botsWithAI++;
        if (bot->GetLevel() >= sPlayerbotAIConfig.botActiveAloneSmartScaleWhenMinLevel &&
            bot->GetLevel() <= sPlayerbotAIConfig.botActiveAloneSmartScaleWhenMaxLevel)
        {
            snapshot.smartScaleEligibleBots++;
        }

        if (botAI->AllowActivity())
        {
            snapshot.botsActive++;
            activeMaps.insert(bot->GetMapId());
            activeZones.insert(bot->GetZoneId());
        }

        switch (botAI->GetState())
        {
            case BOT_STATE_NON_COMBAT:
                snapshot.engineNonCombat++;
                break;
            case BOT_STATE_COMBAT:
                snapshot.engineCombat++;
                break;
            default:
                snapshot.engineDead++;
                break;
        }
    }

    snapshot.botMapCount = static_cast<uint32>(mapCounts.size());
    snapshot.activeBotMapCount = static_cast<uint32>(activeMaps.size());
    snapshot.botZoneCount = static_cast<uint32>(zoneCounts.size());
    snapshot.activeBotZoneCount = static_cast<uint32>(activeZones.size());
    snapshot.botsActiveDelta = CountDelta(snapshot.botsActive, _previousBotsActive);

    snapshot.activityTargetPercent = std::min<uint32>(sPlayerbotAIConfig.botActiveAlone, 100);
    PlayerbotSmartScaleDecision smartScale = PlayerbotSmartScale::Evaluate(snapshot.activityTargetPercent);
    snapshot.smartScaleEnabled = smartScale.state != PlayerbotSmartScaleState::Disabled;
    snapshot.smartScaleMetric = PlayerbotSmartScale::GetMetricName(smartScale.metric);
    snapshot.smartScaleState = PlayerbotSmartScale::GetStateName(smartScale.state);
    snapshot.smartScaleObservedMs = smartScale.observedUpdateMs;
    snapshot.smartScaleEffectivePercent = smartScale.effectiveActivityPercent;
    snapshot.smartScaleMinimumPercent = smartScale.minimumActivityPercent;
    snapshot.smartScaleFloorMs = smartScale.floorMs;
    snapshot.smartScaleCeilingMs = smartScale.ceilingMs;

    uint32 smartScaleIneligibleBots = snapshot.botsWithAI - snapshot.smartScaleEligibleBots;
    snapshot.activityRotationTargetCount =
        (snapshot.botsWithAI * snapshot.activityTargetPercent) / 100;
    snapshot.activityEffectiveTargetCount =
        ((snapshot.smartScaleEligibleBots * snapshot.smartScaleEffectivePercent) +
            (smartScaleIneligibleBots * snapshot.activityTargetPercent)) / 100;
    snapshot.activitySuppressedTargetCount =
        snapshot.activityRotationTargetCount - snapshot.activityEffectiveTargetCount;

    snapshot.tickDatasetSize = sWorldUpdateTime.GetDatasetSize();
    snapshot.tickLastMs = sWorldUpdateTime.GetLastUpdateTime();
    snapshot.tickMeanMs = sWorldUpdateTime.GetAverageUpdateTime();
    snapshot.tickSmartScaleMaxMs = sWorldUpdateTime.GetMaxUpdateTimeOfCurrentTable();
    snapshot.tickLifetimeMaxMs = sWorldUpdateTime.GetMaxUpdateTime();
    snapshot.tickIntervalMaxMs = _intervalTickMaxMs;
    snapshot.tickIntervalOver50Ms = _intervalTicksOver50Ms;
    snapshot.tickIntervalOver100Ms = _intervalTicksOver100Ms;
    snapshot.tickIntervalOver500Ms = _intervalTicksOver500Ms;
    snapshot.tickIntervalOver1000Ms = _intervalTicksOver1000Ms;
    if (snapshot.tickDatasetSize)
    {
        snapshot.tickP50Ms = sWorldUpdateTime.GetPercentile(50);
        snapshot.tickP95Ms = sWorldUpdateTime.GetPercentile(95);
        snapshot.tickP99Ms = sWorldUpdateTime.GetPercentile(99);
        snapshot.tickWindowMaxMs = sWorldUpdateTime.GetPercentile(100);
    }

    PlayerbotWorldThreadProcessor::Statistics queue =
        PlayerbotWorldThreadProcessor::instance().GetStatistics(closeInterval);
    snapshot.queueEnabled = queue.processingEnabled;
    snapshot.queueCurrent = queue.currentQueueSize;
    snapshot.queueCapacity = queue.queueCapacity;
    snapshot.queueHighWater = queue.queueHighWaterMark;
    snapshot.queueIntervalHighWater = queue.intervalQueueHighWaterMark;
    snapshot.queueBatchSize = queue.batchSize;
    snapshot.queueOldestMs = queue.oldestQueuedOperationAgeMs;
    snapshot.queueWaitAverageMs = queue.averageQueueWaitTimeMs;
    uint64 queueWaitTimeDelta = CounterDelta(queue.totalQueueWaitTimeMs, _queueBaseline.queueWaitTimeMs);
    uint64 queueWaitSamplesDelta = CounterDelta(queue.queueWaitSamples, _queueBaseline.queueWaitSamples);
    snapshot.queueIntervalWaitAverageMs = AverageInterval(queueWaitTimeDelta, queueWaitSamplesDelta);
    snapshot.queueWaitMaxMs = queue.maxQueueWaitTimeMs;
    snapshot.queueIntervalWaitMaxMs = queue.intervalMaxQueueWaitTimeMs;
    snapshot.queueExecutionAverageMs = queue.averageExecutionTimeMs;
    uint64 executionTimeDelta = CounterDelta(queue.totalExecutionTimeMs, _queueBaseline.executionTimeMs);
    uint64 executionSamplesDelta = CounterDelta(queue.executionSamples, _queueBaseline.executionSamples);
    snapshot.queueIntervalExecutionAverageMs = AverageInterval(executionTimeDelta, executionSamplesDelta);
    snapshot.queueExecutionMaxMs = queue.maxExecutionTimeMs;
    snapshot.queueIntervalExecutionMaxMs = queue.intervalMaxExecutionTimeMs;
    snapshot.queueOperationsQueued = queue.totalOperationsQueued;
    snapshot.queueOperationsQueuedDelta =
        CounterDelta(queue.totalOperationsQueued, _queueBaseline.queued);
    snapshot.queueOperationsProcessed = queue.totalOperationsProcessed;
    snapshot.queueOperationsProcessedDelta =
        CounterDelta(queue.totalOperationsProcessed, _queueBaseline.processed);
    snapshot.queueOperationsFailed = queue.totalOperationsFailed;
    snapshot.queueOperationsFailedDelta =
        CounterDelta(queue.totalOperationsFailed, _queueBaseline.failed);
    snapshot.queueOperationsSkipped = queue.totalOperationsSkipped;
    snapshot.queueOperationsSkippedDelta =
        CounterDelta(queue.totalOperationsSkipped, _queueBaseline.skipped);
    snapshot.queueOperationsDropped = queue.totalOperationsDropped;
    snapshot.queueOperationsDroppedDelta =
        CounterDelta(queue.totalOperationsDropped, _queueBaseline.dropped);

    for (auto const& operation : queue.operations)
    {
        PlayerbotWorldThreadProcessor::OperationStatistics const& current = operation.second;
        QueueCounterBaseline const& previous = _queueOperationBaselines[operation.first];
        PlayerbotQueueOperationTelemetry operationTelemetry;
        operationTelemetry.name = operation.first;
        operationTelemetry.queuedTotal = current.totalQueued;
        operationTelemetry.queuedDelta = CounterDelta(current.totalQueued, previous.queued);
        operationTelemetry.processedTotal = current.totalProcessed;
        operationTelemetry.processedDelta = CounterDelta(current.totalProcessed, previous.processed);
        operationTelemetry.failedTotal = current.totalFailed;
        operationTelemetry.failedDelta = CounterDelta(current.totalFailed, previous.failed);
        operationTelemetry.skippedTotal = current.totalSkipped;
        operationTelemetry.skippedDelta = CounterDelta(current.totalSkipped, previous.skipped);
        operationTelemetry.droppedTotal = current.totalDropped;
        operationTelemetry.droppedDelta = CounterDelta(current.totalDropped, previous.dropped);
        operationTelemetry.currentQueued = current.currentQueued;
        operationTelemetry.queueHighWater = current.queueHighWaterMark;
        operationTelemetry.queueIntervalHighWater = current.intervalQueueHighWaterMark;
        operationTelemetry.queueWaitAverageMs =
            AverageInterval(current.totalQueueWaitTimeMs, current.queueWaitSamples);
        uint64 waitTimeDelta = CounterDelta(current.totalQueueWaitTimeMs, previous.queueWaitTimeMs);
        uint64 waitSamplesDelta = CounterDelta(current.queueWaitSamples, previous.queueWaitSamples);
        operationTelemetry.queueIntervalWaitAverageMs = AverageInterval(waitTimeDelta, waitSamplesDelta);
        operationTelemetry.queueWaitMaxMs = current.maxQueueWaitTimeMs;
        operationTelemetry.queueIntervalWaitMaxMs = current.intervalMaxQueueWaitTimeMs;
        operationTelemetry.executionAverageMs =
            AverageInterval(current.totalExecutionTimeMs, current.executionSamples);
        uint64 operationExecutionTimeDelta =
            CounterDelta(current.totalExecutionTimeMs, previous.executionTimeMs);
        uint64 operationExecutionSamplesDelta =
            CounterDelta(current.executionSamples, previous.executionSamples);
        operationTelemetry.executionIntervalAverageMs =
            AverageInterval(operationExecutionTimeDelta, operationExecutionSamplesDelta);
        operationTelemetry.executionMaxMs = current.maxExecutionTimeMs;
        operationTelemetry.executionIntervalMaxMs = current.intervalMaxExecutionTimeMs;
        snapshot.queueOperations.push_back(operationTelemetry);
    }

    if (closeInterval)
    {
        _previousBotsOnline = snapshot.botsOnline;
        _previousBotsActive = snapshot.botsActive;
        _queueBaseline = {queue.totalOperationsQueued,
                          queue.totalOperationsProcessed,
                          queue.totalOperationsFailed,
                          queue.totalOperationsSkipped,
                          queue.totalOperationsDropped,
                          queue.totalQueueWaitTimeMs,
                          queue.queueWaitSamples,
                          queue.totalExecutionTimeMs,
                          queue.executionSamples};

        for (auto const& operation : queue.operations)
        {
            PlayerbotWorldThreadProcessor::OperationStatistics const& current = operation.second;
            _queueOperationBaselines[operation.first] = {
                current.totalQueued,
                current.totalProcessed,
                current.totalFailed,
                current.totalSkipped,
                current.totalDropped,
                current.totalQueueWaitTimeMs,
                current.queueWaitSamples,
                current.totalExecutionTimeMs,
                current.executionSamples};
        }

        _intervalElapsedMs = 0;
        _intervalTickMaxMs = 0;
        _intervalTicksOver50Ms = 0;
        _intervalTicksOver100Ms = 0;
        _intervalTicksOver500Ms = 0;
        _intervalTicksOver1000Ms = 0;
    }

    return snapshot;
}

void PlayerbotTelemetry::LogSnapshot()
{
    LogSnapshot(CaptureSnapshot(false));
}

void PlayerbotTelemetry::LogSnapshot(PlayerbotTelemetrySnapshot const& snapshot) const
{
    char const* snapshotKind = snapshot.intervalComplete ? "periodic" : "on_demand";
    LOG_INFO("playerbots.telemetry",
             "schema={} run_id={} seq={} captured_epoch_ms={} snapshot={} interval_ms={} part=population "
             "real_players={} bots_online={} bots_online_delta={} bots_with_ai={} bots_missing_ai={} bots_active={} "
             "bots_active_delta={} bots_moving={} bots_in_combat={} bots_dead={} engine_noncombat={} "
             "engine_combat={} engine_dead={} bot_maps={} active_bot_maps={} bot_zones={} active_bot_zones={} "
             "busiest_map_id={} busiest_map_bots={} busiest_zone_id={} busiest_zone_bots={} activity_target_pct={} "
             "activity_rotation_target={} activity_effective_target={} activity_suppressed_target={} "
             "smart_scale={} smart_scale_metric={} smart_scale_state={} smart_scale_observed_ms={} "
             "smart_scale_effective_pct={} smart_scale_minimum_pct={} smart_scale_eligible_bots={} "
             "smart_scale_floor_ms={} smart_scale_ceiling_ms={}",
             snapshot.schemaVersion, snapshot.runId, snapshot.sequence, snapshot.capturedEpochMs, snapshotKind,
             snapshot.intervalMs, snapshot.realPlayers, snapshot.botsOnline, snapshot.botsOnlineDelta,
             snapshot.botsWithAI, snapshot.botsMissingAI, snapshot.botsActive, snapshot.botsActiveDelta,
             snapshot.botsMoving, snapshot.botsInCombat, snapshot.botsDead, snapshot.engineNonCombat,
             snapshot.engineCombat, snapshot.engineDead, snapshot.botMapCount, snapshot.activeBotMapCount,
             snapshot.botZoneCount, snapshot.activeBotZoneCount, snapshot.busiestMapId, snapshot.busiestMapBots,
             snapshot.busiestZoneId, snapshot.busiestZoneBots, snapshot.activityTargetPercent,
             snapshot.activityRotationTargetCount, snapshot.activityEffectiveTargetCount,
             snapshot.activitySuppressedTargetCount, snapshot.smartScaleEnabled ? 1 : 0,
             snapshot.smartScaleMetric, snapshot.smartScaleState, snapshot.smartScaleObservedMs,
             snapshot.smartScaleEffectivePercent, snapshot.smartScaleMinimumPercent,
             snapshot.smartScaleEligibleBots, snapshot.smartScaleFloorMs, snapshot.smartScaleCeilingMs);

    LOG_INFO("playerbots.telemetry",
             "schema={} run_id={} seq={} captured_epoch_ms={} snapshot={} interval_ms={} part=tick "
             "tick_samples={} tick_last_ms={} tick_mean_ms={} tick_p50_ms={} tick_p95_ms={} tick_p99_ms={} "
             "tick_window_max_ms={} tick_smart_scale_max_ms={} tick_lifetime_max_ms={} tick_interval_max_ms={} "
             "tick_interval_over_50_ms={} tick_interval_over_100_ms={} tick_interval_over_500_ms={} "
             "tick_interval_over_1000_ms={}",
             snapshot.schemaVersion, snapshot.runId, snapshot.sequence, snapshot.capturedEpochMs, snapshotKind,
             snapshot.intervalMs, snapshot.tickDatasetSize, snapshot.tickLastMs, snapshot.tickMeanMs,
             snapshot.tickP50Ms, snapshot.tickP95Ms, snapshot.tickP99Ms, snapshot.tickWindowMaxMs,
             snapshot.tickSmartScaleMaxMs, snapshot.tickLifetimeMaxMs, snapshot.tickIntervalMaxMs,
             snapshot.tickIntervalOver50Ms, snapshot.tickIntervalOver100Ms, snapshot.tickIntervalOver500Ms,
             snapshot.tickIntervalOver1000Ms);

    LOG_INFO("playerbots.telemetry",
             "schema={} run_id={} seq={} captured_epoch_ms={} snapshot={} interval_ms={} part=queue "
             "queue_enabled={} queue_current={} queue_capacity={} queue_high_water={} queue_interval_high_water={} "
             "queue_batch_size={} queue_oldest_ms={} queue_wait_ema_ms={} queue_interval_wait_avg_ms={} "
             "queue_wait_max_ms={} queue_interval_wait_max_ms={} queue_exec_ema_ms={} "
             "queue_interval_exec_avg_ms={} queue_exec_max_ms={} queue_interval_exec_max_ms={} "
             "queue_queued={} queue_queued_delta={} queue_processed={} queue_processed_delta={} queue_failed={} "
             "queue_failed_delta={} queue_skipped={} queue_skipped_delta={} queue_dropped={} queue_dropped_delta={}",
             snapshot.schemaVersion, snapshot.runId, snapshot.sequence, snapshot.capturedEpochMs, snapshotKind,
             snapshot.intervalMs, snapshot.queueEnabled ? 1 : 0, snapshot.queueCurrent, snapshot.queueCapacity,
             snapshot.queueHighWater, snapshot.queueIntervalHighWater, snapshot.queueBatchSize,
             snapshot.queueOldestMs, snapshot.queueWaitAverageMs, snapshot.queueIntervalWaitAverageMs,
             snapshot.queueWaitMaxMs, snapshot.queueIntervalWaitMaxMs, snapshot.queueExecutionAverageMs,
             snapshot.queueIntervalExecutionAverageMs, snapshot.queueExecutionMaxMs,
             snapshot.queueIntervalExecutionMaxMs, snapshot.queueOperationsQueued,
             snapshot.queueOperationsQueuedDelta, snapshot.queueOperationsProcessed,
             snapshot.queueOperationsProcessedDelta, snapshot.queueOperationsFailed,
             snapshot.queueOperationsFailedDelta, snapshot.queueOperationsSkipped,
             snapshot.queueOperationsSkippedDelta, snapshot.queueOperationsDropped,
             snapshot.queueOperationsDroppedDelta);

    for (PlayerbotQueueOperationTelemetry const& operation : snapshot.queueOperations)
    {
        LOG_INFO("playerbots.telemetry.queue",
                 "schema={} run_id={} seq={} captured_epoch_ms={} snapshot={} interval_ms={} operation={} "
                 "current={} high_water={} interval_high_water={} "
                 "queued={} queued_delta={} processed={} processed_delta={} failed={} failed_delta={} "
                 "skipped={} skipped_delta={} dropped={} dropped_delta={} wait_avg_ms={} "
                 "interval_wait_avg_ms={} wait_max_ms={} interval_wait_max_ms={} exec_avg_ms={} "
                 "interval_exec_avg_ms={} exec_max_ms={} interval_exec_max_ms={}",
                 snapshot.schemaVersion, snapshot.runId, snapshot.sequence, snapshot.capturedEpochMs, snapshotKind,
                 snapshot.intervalMs, operation.name, operation.currentQueued, operation.queueHighWater,
                 operation.queueIntervalHighWater, operation.queuedTotal, operation.queuedDelta,
                 operation.processedTotal, operation.processedDelta, operation.failedTotal,
                 operation.failedDelta, operation.skippedTotal, operation.skippedDelta, operation.droppedTotal,
                 operation.droppedDelta, operation.queueWaitAverageMs, operation.queueIntervalWaitAverageMs,
                 operation.queueWaitMaxMs, operation.queueIntervalWaitMaxMs, operation.executionAverageMs,
                 operation.executionIntervalAverageMs, operation.executionMaxMs,
                 operation.executionIntervalMaxMs);
    }
}
