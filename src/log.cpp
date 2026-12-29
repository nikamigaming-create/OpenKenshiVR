// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <mutex>
#include <share.h>
#include "okvr/log.hpp"

namespace okvr {
void log(const char* format, ...) {
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    char text[2048];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    OutputDebugStringA(text);
    OutputDebugStringA("\n");
    char path[32768];
    auto n = GetEnvironmentVariableA("OKVR_LOG", path, sizeof(path));
    // Reading a live log must not drop samples when the writer reopens it.
    FILE* file = _fsopen(n && n < sizeof(path) ? path : "OpenKenshiVR.log", "a", _SH_DENYNO);
    if (file) {
        fprintf(file, "%llu %s\n", GetTickCount64(), text);
        fclose(file);
    }
}
} // namespace okvr
