#pragma once

#include <QFile>

#ifdef Q_OS_WIN
#include <windows.h>
#include <winioctl.h>
#include <io.h>

inline bool markFileSparse(QFile &file) {
    if (!file.isOpen()) return false;
    const intptr_t nativeHandle = _get_osfhandle(static_cast<int>(file.handle()));
    if (nativeHandle == -1) return false;
    DWORD ignored = 0;
    return DeviceIoControl(reinterpret_cast<HANDLE>(nativeHandle), FSCTL_SET_SPARSE,
                           nullptr, 0, nullptr, 0, &ignored, nullptr) != 0;
}

inline void lowerFileIoPriority(QFile &file) {
    const intptr_t nativeHandle = _get_osfhandle(static_cast<int>(file.handle()));
    if (nativeHandle == -1) return;
    FILE_IO_PRIORITY_HINT_INFO hint{};
    hint.PriorityHint = IoPriorityHintVeryLow;
    SetFileInformationByHandle(reinterpret_cast<HANDLE>(nativeHandle), FileIoPriorityHintInfo,
                               &hint, sizeof(hint));
}
#else
inline bool markFileSparse(QFile &) { return true; }
inline void lowerFileIoPriority(QFile &) {}
#endif
