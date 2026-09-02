/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PlayerbotSmartScale.h"

#include <algorithm>

#include "PlayerbotAIConfig.h"
#include "UpdateTime.h"

PlayerbotSmartScaleDecision PlayerbotSmartScale::Evaluate(uint32 baseActivityPercent)
{
    PlayerbotSmartScaleDecision decision;
    decision.metric = GetConfiguredMetric();
    decision.baseActivityPercent = std::min<uint32>(baseActivityPercent, 100);
    decision.minimumActivityPercent = std::min(
        sPlayerbotAIConfig.botActiveAloneSmartScaleMinActivity, decision.baseActivityPercent);
    decision.floorMs = sPlayerbotAIConfig.botActiveAloneSmartScaleDiffLimitfloor;
    decision.ceilingMs = sPlayerbotAIConfig.botActiveAloneSmartScaleDiffLimitCeiling;
    decision.observedUpdateMs = GetObservedUpdateTime(decision.metric);

    if (!sPlayerbotAIConfig.botActiveAloneSmartScale)
    {
        decision.state = PlayerbotSmartScaleState::Disabled;
        decision.effectiveActivityPercent = decision.baseActivityPercent;
        return decision;
    }

    decision.effectiveActivityPercent = CalculateEffectiveActivity(
        decision.baseActivityPercent, decision.minimumActivityPercent, decision.observedUpdateMs,
        decision.floorMs, decision.ceilingMs);

    if (decision.effectiveActivityPercent == decision.baseActivityPercent)
        decision.state = PlayerbotSmartScaleState::Healthy;
    else if (decision.effectiveActivityPercent == decision.minimumActivityPercent)
        decision.state = PlayerbotSmartScaleState::Suspended;
    else
        decision.state = PlayerbotSmartScaleState::Reducing;

    return decision;
}

uint32 PlayerbotSmartScale::CalculateEffectiveActivity(uint32 baseActivityPercent,
    uint32 minimumActivityPercent, uint32 observedUpdateMs, uint32 floorMs, uint32 ceilingMs)
{
    baseActivityPercent = std::min<uint32>(baseActivityPercent, 100);
    minimumActivityPercent = std::min(minimumActivityPercent, baseActivityPercent);

    if (ceilingMs <= floorMs)
        return observedUpdateMs > ceilingMs ? minimumActivityPercent : baseActivityPercent;

    if (observedUpdateMs <= floorMs)
        return baseActivityPercent;

    if (observedUpdateMs >= ceilingMs)
        return minimumActivityPercent;

    uint64 activityRange = baseActivityPercent - minimumActivityPercent;
    uint64 lagAboveFloor = observedUpdateMs - floorMs;
    uint64 scaleRange = ceilingMs - floorMs;
    uint32 reduction = static_cast<uint32>((activityRange * lagAboveFloor) / scaleRange);
    return baseActivityPercent - reduction;
}

char const* PlayerbotSmartScale::GetMetricName(PlayerbotSmartScaleMetric metric)
{
    switch (metric)
    {
        case PlayerbotSmartScaleMetric::RollingMax:
            return "rolling_max";
        case PlayerbotSmartScaleMetric::RollingP95:
            return "rolling_p95";
        default:
            return "rolling_mean";
    }
}

char const* PlayerbotSmartScale::GetStateName(PlayerbotSmartScaleState state)
{
    switch (state)
    {
        case PlayerbotSmartScaleState::Healthy:
            return "healthy";
        case PlayerbotSmartScaleState::Reducing:
            return "reducing";
        case PlayerbotSmartScaleState::Suspended:
            return "suspended";
        default:
            return "disabled";
    }
}

PlayerbotSmartScaleMetric PlayerbotSmartScale::GetConfiguredMetric()
{
    uint32 configuredMetric = std::min<uint32>(sPlayerbotAIConfig.botActiveAloneSmartScaleMetric, 2);
    return static_cast<PlayerbotSmartScaleMetric>(configuredMetric);
}

uint32 PlayerbotSmartScale::GetObservedUpdateTime(PlayerbotSmartScaleMetric metric)
{
    if (!sWorldUpdateTime.GetDatasetSize())
        return 0;

    switch (metric)
    {
        case PlayerbotSmartScaleMetric::RollingMax:
            return sWorldUpdateTime.GetMaxUpdateTimeOfCurrentTable();
        case PlayerbotSmartScaleMetric::RollingP95:
            return sWorldUpdateTime.GetPercentile(95);
        default:
            return sWorldUpdateTime.GetAverageUpdateTime();
    }
}
