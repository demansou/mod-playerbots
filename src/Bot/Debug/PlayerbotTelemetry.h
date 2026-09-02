/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_PLAYERBOTTELEMETRY_H
#define PLAYERBOTS_PLAYERBOTTELEMETRY_H

#include <map>
#include <string>
#include <vector>

#include "Define.h"

struct PlayerbotQueueOperationTelemetry
{
    std::string name;
    uint64 queuedTotal = 0;
    uint64 queuedDelta = 0;
    uint64 processedTotal = 0;
    uint64 processedDelta = 0;
    uint64 failedTotal = 0;
    uint64 failedDelta = 0;
    uint64 skippedTotal = 0;
    uint64 skippedDelta = 0;
    uint64 droppedTotal = 0;
    uint64 droppedDelta = 0;
    uint32 currentQueued = 0;
    uint32 queueHighWater = 0;
    uint32 queueIntervalHighWater = 0;
    uint32 queueWaitAverageMs = 0;
    uint32 queueIntervalWaitAverageMs = 0;
    uint32 queueWaitMaxMs = 0;
    uint32 queueIntervalWaitMaxMs = 0;
    uint32 executionAverageMs = 0;
    uint32 executionIntervalAverageMs = 0;
    uint32 executionMaxMs = 0;
    uint32 executionIntervalMaxMs = 0;
};

struct PlayerbotTelemetrySnapshot
{
    uint32 schemaVersion = 3;
    uint64 runId = 0;
    uint64 sequence = 0;
    uint64 capturedEpochMs = 0;
    uint64 intervalMs = 0;
    bool intervalComplete = false;

    uint32 realPlayers = 0;
    uint32 botsOnline = 0;
    int32 botsOnlineDelta = 0;
    uint32 botsWithAI = 0;
    uint32 botsMissingAI = 0;
    uint32 botsActive = 0;
    int32 botsActiveDelta = 0;
    uint32 botsMoving = 0;
    uint32 botsInCombat = 0;
    uint32 botsDead = 0;
    uint32 engineNonCombat = 0;
    uint32 engineCombat = 0;
    uint32 engineDead = 0;
    uint32 botMapCount = 0;
    uint32 activeBotMapCount = 0;
    uint32 botZoneCount = 0;
    uint32 activeBotZoneCount = 0;
    uint32 busiestMapId = 0;
    uint32 busiestMapBots = 0;
    uint32 busiestZoneId = 0;
    uint32 busiestZoneBots = 0;

    uint32 activityTargetPercent = 0;
    uint32 activityRotationTargetCount = 0;
    uint32 activityEffectiveTargetCount = 0;
    uint32 activitySuppressedTargetCount = 0;
    bool smartScaleEnabled = false;
    std::string smartScaleMetric;
    std::string smartScaleState;
    uint32 smartScaleObservedMs = 0;
    uint32 smartScaleEffectivePercent = 0;
    uint32 smartScaleMinimumPercent = 0;
    uint32 smartScaleEligibleBots = 0;
    uint32 smartScaleFloorMs = 0;
    uint32 smartScaleCeilingMs = 0;

    uint32 tickDatasetSize = 0;
    uint32 tickLastMs = 0;
    uint32 tickMeanMs = 0;
    uint32 tickP50Ms = 0;
    uint32 tickP95Ms = 0;
    uint32 tickP99Ms = 0;
    uint32 tickWindowMaxMs = 0;
    uint32 tickSmartScaleMaxMs = 0;
    uint32 tickLifetimeMaxMs = 0;
    uint32 tickIntervalMaxMs = 0;
    uint64 tickIntervalOver50Ms = 0;
    uint64 tickIntervalOver100Ms = 0;
    uint64 tickIntervalOver500Ms = 0;
    uint64 tickIntervalOver1000Ms = 0;

    bool queueEnabled = true;
    uint32 queueCurrent = 0;
    uint32 queueCapacity = 0;
    uint32 queueHighWater = 0;
    uint32 queueIntervalHighWater = 0;
    uint32 queueBatchSize = 0;
    uint32 queueOldestMs = 0;
    uint32 queueWaitAverageMs = 0;
    uint32 queueIntervalWaitAverageMs = 0;
    uint32 queueWaitMaxMs = 0;
    uint32 queueIntervalWaitMaxMs = 0;
    uint32 queueExecutionAverageMs = 0;
    uint32 queueIntervalExecutionAverageMs = 0;
    uint32 queueExecutionMaxMs = 0;
    uint32 queueIntervalExecutionMaxMs = 0;
    uint64 queueOperationsQueued = 0;
    uint64 queueOperationsQueuedDelta = 0;
    uint64 queueOperationsProcessed = 0;
    uint64 queueOperationsProcessedDelta = 0;
    uint64 queueOperationsFailed = 0;
    uint64 queueOperationsFailedDelta = 0;
    uint64 queueOperationsSkipped = 0;
    uint64 queueOperationsSkippedDelta = 0;
    uint64 queueOperationsDropped = 0;
    uint64 queueOperationsDroppedDelta = 0;
    std::vector<PlayerbotQueueOperationTelemetry> queueOperations;
};

class PlayerbotTelemetry
{
public:
    static PlayerbotTelemetry& instance()
    {
        static PlayerbotTelemetry instance;

        return instance;
    }

    void Update(uint32 diff);
    PlayerbotTelemetrySnapshot CaptureSnapshot(bool closeInterval = false);
    void LogSnapshot();
    void LogSnapshot(PlayerbotTelemetrySnapshot const& snapshot) const;

private:
    struct QueueCounterBaseline
    {
        uint64 queued = 0;
        uint64 processed = 0;
        uint64 failed = 0;
        uint64 skipped = 0;
        uint64 dropped = 0;
        uint64 queueWaitTimeMs = 0;
        uint64 queueWaitSamples = 0;
        uint64 executionTimeMs = 0;
        uint64 executionSamples = 0;
    };

    PlayerbotTelemetry() = default;
    PlayerbotTelemetry(PlayerbotTelemetry const&) = delete;
    PlayerbotTelemetry& operator=(PlayerbotTelemetry const&) = delete;

    uint64 _runId = 0;
    uint64 _sequence = 0;
    uint64 _intervalElapsedMs = 0;
    uint32 _intervalTickMaxMs = 0;
    uint64 _intervalTicksOver50Ms = 0;
    uint64 _intervalTicksOver100Ms = 0;
    uint64 _intervalTicksOver500Ms = 0;
    uint64 _intervalTicksOver1000Ms = 0;
    uint32 _previousBotsOnline = 0;
    uint32 _previousBotsActive = 0;
    QueueCounterBaseline _queueBaseline;
    std::map<std::string, QueueCounterBaseline> _queueOperationBaselines;
};

#define sPlayerbotTelemetry PlayerbotTelemetry::instance()

#endif
