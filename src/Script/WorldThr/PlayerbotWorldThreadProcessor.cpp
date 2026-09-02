/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PlayerbotWorldThreadProcessor.h"
#include "Log.h"
#include "Timer.h"
#include <algorithm>
#include <vector>

namespace
{
uint32 UpdateMovingAverage(uint32 currentAverage, uint32 sample)
{
    if (!currentAverage)
        return sample;

    return static_cast<uint32>((static_cast<uint64>(currentAverage) * 9 + sample) / 10);
}
}

void PlayerbotWorldThreadProcessor::Update(uint32 diff)
{
    if (!m_enabled)
        return;

    // Accumulate time
    m_timeSinceLastUpdate += diff;

    // Don't process too frequently to reduce overhead
    if (m_timeSinceLastUpdate < m_updateInterval)
        return;

    m_timeSinceLastUpdate = 0;

    // Check queue health (warn if getting full)
    CheckQueueHealth();

    // Process a batch of operations
    ProcessBatch();
}

bool PlayerbotWorldThreadProcessor::QueueOperation(std::unique_ptr<PlayerbotOperation> operation)
{
    if (!operation)
    {
        LOG_ERROR("playerbots", "Attempted to queue null operation");
        return false;
    }

    std::string operationName = operation->GetName();
    std::lock_guard<std::mutex> lock(m_queueMutex);

    // Check if queue is full
    if (m_operationQueue.size() >= m_maxQueueSize)
    {
        LOG_ERROR("playerbots",
                  "PlayerbotWorldThreadProcessor queue is full ({} operations). Dropping operation: {}",
                  m_maxQueueSize, operation->GetName());

        std::lock_guard<std::mutex> statsLock(m_statsMutex);
        m_stats.totalOperationsDropped++;
        m_stats.operations[operationName].totalDropped++;
        return false;
    }

    // Queue the operation
    m_operationQueue.push({std::move(operation), getMSTime(), operationName});

    // Update statistics
    {
        std::lock_guard<std::mutex> statsLock(m_statsMutex);
        m_stats.totalOperationsQueued++;
        OperationStatistics& operationStats = m_stats.operations[operationName];
        operationStats.totalQueued++;
        operationStats.currentQueued++;
        operationStats.queueHighWaterMark =
            std::max(operationStats.queueHighWaterMark, operationStats.currentQueued);
        operationStats.intervalQueueHighWaterMark =
            std::max(operationStats.intervalQueueHighWaterMark, operationStats.currentQueued);
        m_stats.currentQueueSize = static_cast<uint32>(m_operationQueue.size());
        m_stats.queueHighWaterMark = std::max(m_stats.queueHighWaterMark, m_stats.currentQueueSize);
        m_stats.intervalQueueHighWaterMark =
            std::max(m_stats.intervalQueueHighWaterMark, m_stats.currentQueueSize);
    }

    return true;
}

void PlayerbotWorldThreadProcessor::ProcessBatch()
{
    // Extract a batch of operations from the queue
    std::vector<QueuedOperation> batch;
    batch.reserve(m_batchSize);

    {
        std::lock_guard<std::mutex> lock(m_queueMutex);

        // Extract up to batchSize operations
        while (!m_operationQueue.empty() && batch.size() < m_batchSize)
        {
            batch.push_back(std::move(m_operationQueue.front()));
            m_operationQueue.pop();
        }

        // Update current queue size stat
        std::lock_guard<std::mutex> statsLock(m_statsMutex);
        for (QueuedOperation const& queuedOperation : batch)
        {
            OperationStatistics& operationStats = m_stats.operations[queuedOperation.name];
            if (operationStats.currentQueued)
                operationStats.currentQueued--;
        }
        m_stats.currentQueueSize = static_cast<uint32>(m_operationQueue.size());
    }

    // Execute operations outside of lock to avoid blocking queue
    uint64 totalExecutionTime = 0;
    uint64 totalQueueWaitTime = 0;
    uint32 maxQueueWaitTime = 0;
    uint32 executedOperations = 0;
    for (QueuedOperation& queuedOperation : batch)
    {
        std::unique_ptr<PlayerbotOperation>& operation = queuedOperation.operation;
        if (!operation)
            continue;

        uint32 queueWaitTime = getMSTimeDiff(queuedOperation.queuedAtMs, getMSTime());
        totalQueueWaitTime += queueWaitTime;
        maxQueueWaitTime = std::max(maxQueueWaitTime, queueWaitTime);

        {
            std::lock_guard<std::mutex> statsLock(m_statsMutex);
            OperationStatistics& operationStats = m_stats.operations[queuedOperation.name];
            operationStats.totalQueueWaitTimeMs += queueWaitTime;
            operationStats.queueWaitSamples++;
            operationStats.maxQueueWaitTimeMs = std::max(operationStats.maxQueueWaitTimeMs, queueWaitTime);
            operationStats.intervalMaxQueueWaitTimeMs =
                std::max(operationStats.intervalMaxQueueWaitTimeMs, queueWaitTime);
            m_stats.totalQueueWaitTimeMs += queueWaitTime;
            m_stats.queueWaitSamples++;
        }

        try
        {
            // Check if operation is still valid
            if (!operation->IsValid())
            {
                LOG_DEBUG("playerbots", "Skipping invalid operation: {}", operation->GetName());

                std::lock_guard<std::mutex> statsLock(m_statsMutex);
                m_stats.totalOperationsSkipped++;
                m_stats.operations[queuedOperation.name].totalSkipped++;
                continue;
            }

            // Time the execution
            uint32 startTime = getMSTime();

            // Execute the operation
            bool success = operation->Execute();

            uint32 executionTime = GetMSTimeDiffToNow(startTime);
            totalExecutionTime += executionTime;
            executedOperations++;

            // Log slow operations
            if (executionTime > 100)
                LOG_WARN("playerbots", "Slow operation: {} took {}ms", operation->GetName(), executionTime);

            // Update statistics
            std::lock_guard<std::mutex> statsLock(m_statsMutex);
            OperationStatistics& operationStats = m_stats.operations[queuedOperation.name];
            operationStats.totalExecutionTimeMs += executionTime;
            operationStats.executionSamples++;
            operationStats.maxExecutionTimeMs = std::max(operationStats.maxExecutionTimeMs, executionTime);
            operationStats.intervalMaxExecutionTimeMs =
                std::max(operationStats.intervalMaxExecutionTimeMs, executionTime);
            m_stats.totalExecutionTimeMs += executionTime;
            m_stats.executionSamples++;
            m_stats.maxExecutionTimeMs = std::max(m_stats.maxExecutionTimeMs, executionTime);
            m_stats.intervalMaxExecutionTimeMs = std::max(m_stats.intervalMaxExecutionTimeMs, executionTime);
            if (success)
            {
                m_stats.totalOperationsProcessed++;
                operationStats.totalProcessed++;
            }
            else
            {
                m_stats.totalOperationsFailed++;
                operationStats.totalFailed++;
                LOG_DEBUG("playerbots", "Operation failed: {}", operation->GetName());
            }
        }
        catch (std::exception const& e)
        {
            LOG_ERROR("playerbots", "Exception in operation {}: {}", operation->GetName(), e.what());

            std::lock_guard<std::mutex> statsLock(m_statsMutex);
            m_stats.totalOperationsFailed++;
            m_stats.operations[queuedOperation.name].totalFailed++;
        }
        catch (...)
        {
            LOG_ERROR("playerbots", "Unknown exception in operation {}", operation->GetName());

            std::lock_guard<std::mutex> statsLock(m_statsMutex);
            m_stats.totalOperationsFailed++;
            m_stats.operations[queuedOperation.name].totalFailed++;
        }
    }

    // Update queue wait and execution time moving averages.
    if (!batch.empty())
    {
        std::lock_guard<std::mutex> statsLock(m_statsMutex);
        uint32 averageQueueWaitTime = static_cast<uint32>(totalQueueWaitTime / batch.size());
        m_stats.averageQueueWaitTimeMs =
            UpdateMovingAverage(m_stats.averageQueueWaitTimeMs, averageQueueWaitTime);
        m_stats.maxQueueWaitTimeMs = std::max(m_stats.maxQueueWaitTimeMs, maxQueueWaitTime);
        m_stats.intervalMaxQueueWaitTimeMs =
            std::max(m_stats.intervalMaxQueueWaitTimeMs, maxQueueWaitTime);

        if (executedOperations)
        {
            uint32 averageExecutionTime = static_cast<uint32>(totalExecutionTime / executedOperations);
            m_stats.averageExecutionTimeMs =
                UpdateMovingAverage(m_stats.averageExecutionTimeMs, averageExecutionTime);
        }
    }
}

void PlayerbotWorldThreadProcessor::CheckQueueHealth()
{
    uint32 queueSize = GetQueueSize();
    uint32 threshold = (m_maxQueueSize * m_queueWarningThreshold) / 100;

    if (queueSize >= threshold)
    {
        LOG_WARN("playerbots",
                 "PlayerbotWorldThreadProcessor queue is {}% full ({}/{}). "
                 "Consider increasing update frequency or batch size.",
                 (queueSize * 100) / m_maxQueueSize, queueSize, m_maxQueueSize);
    }
}

uint32 PlayerbotWorldThreadProcessor::GetQueueSize() const
{
    std::lock_guard<std::mutex> lock(m_queueMutex);
    return static_cast<uint32>(m_operationQueue.size());
}

void PlayerbotWorldThreadProcessor::ClearQueue()
{
    std::lock_guard<std::mutex> lock(m_queueMutex);

    uint32 cleared = static_cast<uint32>(m_operationQueue.size());
    if (cleared > 0)
        LOG_INFO("playerbots", "Clearing {} queued operations", cleared);

    // Clear the queue
    while (!m_operationQueue.empty())
        m_operationQueue.pop();

    // Reset queue size stat
    std::lock_guard<std::mutex> statsLock(m_statsMutex);
    m_stats.currentQueueSize = 0;
    for (auto& operation : m_stats.operations)
        operation.second.currentQueued = 0;
}

PlayerbotWorldThreadProcessor::Statistics PlayerbotWorldThreadProcessor::GetStatistics(bool resetInterval)
{
    uint32 currentQueueSize = 0;
    uint32 oldestQueuedOperationAgeMs = 0;
    std::lock_guard<std::mutex> queueLock(m_queueMutex);
    currentQueueSize = static_cast<uint32>(m_operationQueue.size());
    if (!m_operationQueue.empty())
        oldestQueuedOperationAgeMs =
            getMSTimeDiff(m_operationQueue.front().queuedAtMs, getMSTime());

    std::lock_guard<std::mutex> statsLock(m_statsMutex);
    Statistics statistics = m_stats;
    statistics.currentQueueSize = currentQueueSize;
    statistics.queueCapacity = m_maxQueueSize;
    statistics.batchSize = m_batchSize;
    statistics.oldestQueuedOperationAgeMs = oldestQueuedOperationAgeMs;
    statistics.processingEnabled = m_enabled;

    if (resetInterval)
    {
        m_stats.intervalQueueHighWaterMark = currentQueueSize;
        m_stats.intervalMaxQueueWaitTimeMs = 0;
        m_stats.intervalMaxExecutionTimeMs = 0;
        for (auto& operation : m_stats.operations)
        {
            operation.second.intervalQueueHighWaterMark = operation.second.currentQueued;
            operation.second.intervalMaxQueueWaitTimeMs = 0;
            operation.second.intervalMaxExecutionTimeMs = 0;
        }
    }

    return statistics;
}
