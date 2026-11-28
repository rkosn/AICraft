#pragma once

#include <QtGlobal>
#include <algorithm>

namespace DownloadResourcePolicy {

constexpr qint64 replyBufferBytes = 256 * 1024;
constexpr qint64 writebackBatchBytes = 32 * 1024 * 1024;
constexpr qint64 minimumWritebackBatchBytes = 1 * 1024 * 1024;
constexpr qint64 rangeSegmentBytes = qint64(1024) * 1024 * 1024;
constexpr double speedSmoothingWeight = 0.35;

inline double smoothDownloadSpeed(double previous, double current) {
    if (current <= 0.0) return 0.0;
    if (previous <= 0.0) return current;
    return previous * (1.0 - speedSmoothingWeight) + current * speedSmoothingWeight;
}

inline qint64 rangeSegmentSize(qint64 fileSize, int threadCount) {
    if (fileSize <= 0 || threadCount <= 0) return 0;
    return qMin(rangeSegmentBytes, (fileSize + threadCount - 1) / threadCount);
}

inline int rangeSegmentCount(qint64 fileSize, int threadCount) {
    const qint64 segmentSize = rangeSegmentSize(fileSize, threadCount);
    if (segmentSize <= 0) return 0;
    return int((fileSize + segmentSize - 1) / segmentSize);
}

inline qint64 remainingDownloadBytes(qint64 totalBytes, qint64 downloadedBytes) {
    if (totalBytes < 0) return -1;
    return qMax<qint64>(0, totalBytes - qBound<qint64>(0, downloadedBytes, totalBytes));
}

inline bool hasEnoughDiskSpace(qint64 availableBytes, qint64 totalBytes, qint64 downloadedBytes) {
    const qint64 remaining = remainingDownloadBytes(totalBytes, downloadedBytes);
    return availableBytes < 0 || remaining < 0 || availableBytes >= remaining;
}

inline int httpRequestLimit(int logicalThreadCount) {
    if (logicalThreadCount <= 0) return 2;
    return qBound(1, logicalThreadCount - 2, 6);
}

inline qint64 rangeThresholdBytes() {
    return qint64(1024) * 1024;
}

inline int rangeThreadCount(qint64 fileSize, int configuredMaximum,
                            int requestBudget, int activeFileSlots) {
    const qint64 gib = qint64(1024) * 1024 * 1024;
    const int sizeBasedLimit = fileSize < gib ? 2 : 6;
    const int perFileBudget = qMax(1, requestBudget / qMax(1, activeFileSlots));
    return qMin(qMin(sizeBasedLimit, configuredMaximum), perFileBudget);
}

inline int hostRangeThreadLimit(int calculatedLimit, int savedLimit) {
    if (calculatedLimit <= 0) return 1;
    return savedLimit > 0 ? qBound(1, savedLimit, calculatedLimit) : calculatedLimit;
}

inline int nextHostRangeThreadLimit(int currentLimit, int calculatedLimit, bool throttled) {
    const int safeCurrent = qBound(1, currentLimit, qMax(1, calculatedLimit));
    if (throttled) return qMax(1, safeCurrent - 1);
    if (currentLimit > calculatedLimit) return currentLimit;
    return qMin(qMax(1, calculatedLimit), safeCurrent + 1);
}

inline qint64 writebackBatchBytesForSpeed(double bytesPerSecond) {
    constexpr double mebibyte = 1024.0 * 1024.0;
    if (bytesPerSecond > 0.0 && bytesPerSecond < 8.0 * mebibyte)
        return minimumWritebackBatchBytes;
    if (bytesPerSecond > 0.0 && bytesPerSecond < 40.0 * mebibyte)
        return 4 * mebibyte;
    return 16 * mebibyte;
}

inline qint64 replyBufferBytesForDiskSpeed(double bytesPerSecond) {
    constexpr double mebibyte = 1024.0 * 1024.0;
    if (bytesPerSecond > 0.0 && bytesPerSecond < 8.0 * mebibyte)
        return 64 * 1024;
    if (bytesPerSecond > 0.0 && bytesPerSecond < 40.0 * mebibyte)
        return 128 * 1024;
    return replyBufferBytes;
}

}
