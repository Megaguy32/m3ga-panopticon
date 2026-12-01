#pragma once

// Whether the machine is genuinely short of memory. Thumbnails stay loaded for the
// whole session; they are only released when this says the system is about to run
// out, and then the ones farthest from the view go first.
//
// Read from /proc/meminfo at most twice a second, from any thread. Low means less than
// 6% of RAM (and under 1.5 GiB) is available; it stays low until 10% (2.5 GiB) is back.
// PANOPTICON_FAKE_LOW_MEMORY=1 forces it, for testing the release path.

#include <QByteArray>
#include <QFile>
#include <QtGlobal>

#include <algorithm>
#include <atomic>
#include <chrono>

namespace memory {

inline qint64 availableKiB(qint64 *totalKiB) {
    QFile f(QStringLiteral("/proc/meminfo"));
    if (!f.open(QIODevice::ReadOnly)) {
        return -1;
    }
    qint64 total = -1;
    qint64 avail = -1;
    while (!f.atEnd() && (total < 0 || avail < 0)) {
        const QByteArray line = f.readLine();
        if (line.startsWith("MemTotal:")) {
            total = line.mid(9).trimmed().split(' ').value(0).toLongLong();
        } else if (line.startsWith("MemAvailable:")) {
            avail = line.mid(13).trimmed().split(' ').value(0).toLongLong();
        }
    }
    *totalKiB = total;
    return avail;
}

inline bool low() {
    static const bool forced = qEnvironmentVariableIntValue("PANOPTICON_FAKE_LOW_MEMORY") > 0;
    if (forced) {
        return true;
    }
    static std::atomic<bool> state{false};
    static std::atomic<qint64> checked{0};
    const qint64 now = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    qint64 last = checked.load(std::memory_order_relaxed);
    if (now - last < 500 || !checked.compare_exchange_strong(last, now)) {
        return state.load(std::memory_order_relaxed);
    }
    qint64 totalKiB = 0;
    const qint64 availKiB = availableKiB(&totalKiB);
    if (availKiB < 0 || totalKiB <= 0) {
        return false;
    }
    const qint64 lowAt = std::max<qint64>(qint64(1536) * 1024, totalKiB / 16);
    const qint64 okAt = std::max<qint64>(qint64(2560) * 1024, totalKiB / 10);
    bool s = state.load(std::memory_order_relaxed);
    if (!s && availKiB < lowAt) {
        s = true;
    } else if (s && availKiB > okAt) {
        s = false;
    }
    state.store(s, std::memory_order_relaxed);
    return s;
}

} // namespace memory
