#pragma once

#include "../common/file_io.h"

inline bool writeDownloadBytes(QIODevice &file, const QByteArray &bytes, qint64 &writtenBytes) {
    if (!writeAll(file, bytes)) return false;
    writtenBytes += bytes.size();
    return true;
}
