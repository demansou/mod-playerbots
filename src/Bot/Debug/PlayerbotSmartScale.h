/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_PLAYERBOTSMARTSCALE_H
#define PLAYERBOTS_PLAYERBOTSMARTSCALE_H

#include "Define.h"

enum class PlayerbotSmartScaleMetric : uint8
{
    RollingMax,
    RollingMean,
    RollingP95
};

enum class PlayerbotSmartScaleState : uint8
{
    Disabled,
    Healthy,
    Reducing,
    Suspended
};

struct PlayerbotSmartScaleDecision
{
    PlayerbotSmartScaleMetric metric = PlayerbotSmartScaleMetric::RollingMean;
    PlayerbotSmartScaleState state = PlayerbotSmartScaleState::Disabled;
    uint32 observedUpdateMs = 0;
    uint32 baseActivityPercent = 0;
    uint32 effectiveActivityPercent = 0;
    uint32 minimumActivityPercent = 0;
    uint32 floorMs = 0;
    uint32 ceilingMs = 0;
};

class PlayerbotSmartScale
{
public:
    static PlayerbotSmartScaleDecision Evaluate(uint32 baseActivityPercent);
    static uint32 CalculateEffectiveActivity(uint32 baseActivityPercent, uint32 minimumActivityPercent,
        uint32 observedUpdateMs, uint32 floorMs, uint32 ceilingMs);
    static char const* GetMetricName(PlayerbotSmartScaleMetric metric);
    static char const* GetStateName(PlayerbotSmartScaleState state);

private:
    static PlayerbotSmartScaleMetric GetConfiguredMetric();
    static uint32 GetObservedUpdateTime(PlayerbotSmartScaleMetric metric);
};

#endif
