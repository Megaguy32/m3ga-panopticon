#pragma once

// Background threads give way to the interface: see src/priority.rs. Linux's
// normal scheduler ignores QThread priorities, but honours a per-thread nice
// value.

#ifdef Q_OS_LINUX
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace priority {

constexpr int Decoding = 10;
constexpr int Watching = 10;

// Lowers the calling thread's priority to `nice`, once per thread
inline void giveWay(int nice) {
#ifdef Q_OS_LINUX
    thread_local int applied = 0;
    if (applied != nice) {
        setpriority(PRIO_PROCESS, gettid(), nice);
        applied = nice;
    }
#else
    Q_UNUSED(nice)
#endif
}

} // namespace priority
