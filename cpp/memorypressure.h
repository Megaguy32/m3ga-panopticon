#pragma once

// How much memory Panopticon may use, and whether the machine is genuinely short of it.
// Thumbnails stay loaded for the whole session; they are only released when the program
// is over its budget or the system is about to run out, and then the ones farthest from
// the view go first.
//
// The budget is a power curve of the memory the program could have (A: what it holds
// now plus what the system has available):  budget = a * A^c  with A in GiB,
// a = 0.0694 GiB and c = 1.555, so it is 15% of A at 4 GiB and 70% at 64 GiB, and never
// more than 70% (nor under 256 MiB). The tighter the machine, the more politely the
// program behaves; the roomier, the more it keeps.
//   A (GiB):  2     4     8     16    32    64+
//   budget:   0.25  0.60  1.8   5.2   15    70% of A
// Other programs using more shrinks A, and the program gives way.
//
// Read from /proc at most four times a second, from any thread. Low means less than
// 6% of RAM (and under 1.5 GiB) is available; it stays low until 10% (2.5 GiB) is back.
// PANOPTICON_FAKE_LOW_MEMORY=1 forces it, for testing the release path;
// PANOPTICON_MEMORY_BUDGET_MIB=N sets the budget, for testing the budget path.

#include <QByteArray>
#include <QFile>
#include <QtGlobal>

#include <unistd.h>
#include <cmath>

#include <algorithm>
#include <atomic>
#include <chrono>

namespace memory {

inline qint64 availableKiB(qint64 *totalKiB) {
    QFile f(QStringLiteral("/proc/meminfo"));
    if (!f.open(QIODevice::ReadOnly)) {
        return -1;
    }
    // (readAll, not atEnd: /proc files report no size, so atEnd() is true from the start)
    qint64 total = -1;
    qint64 avail = -1;
    for (const QByteArray &line : f.readAll().split('\n')) {
        if (line.startsWith("MemTotal:")) {
            total = line.mid(9).trimmed().split(' ').value(0).toLongLong();
        } else if (line.startsWith("MemAvailable:")) {
            avail = line.mid(13).trimmed().split(' ').value(0).toLongLong();
        }
    }
    *totalKiB = total;
    return avail;
}

// The most memory the program may use when it could have `couldHave` bytes in all
inline qint64 budgetFor(qint64 couldHave) {
    constexpr double kGiB = 1073741824.0;
    constexpr double kA = 0.0694;  // GiB, the budget at 1 GiB
    constexpr double kC = 1.555;   // the power
    const double a = double(couldHave);
    const double curve = kA * std::pow(a / kGiB, kC) * kGiB;
    return qint64(std::min(0.70 * a, std::max(256.0 * 1048576.0, curve)));
}

inline qint64 residentBytes() {
    QFile f(QStringLiteral("/proc/self/statm"));
    if (!f.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QList<QByteArray> fields = f.readAll().trimmed().split(' ');
    return fields.size() > 1 ? fields.at(1).toLongLong() * sysconf(_SC_PAGESIZE) : -1;
}

struct Budget {
    qint64 resident = 0;
    qint64 budget = 0;
};

// Read again at most every 250 ms (or at once, with `fresh`)
inline Budget budget(bool fresh = false) {
    static const qint64 forced = qint64(qEnvironmentVariableIntValue("PANOPTICON_MEMORY_BUDGET_MIB")) << 20;
    static std::atomic<qint64> resident{0};
    static std::atomic<qint64> limit{0};
    static std::atomic<qint64> checked{0};
    const qint64 now = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    qint64 last = checked.load(std::memory_order_relaxed);
    if ((fresh || now - last >= 250) && checked.compare_exchange_strong(last, now)) {
        qint64 totalKiB = 0;
        const qint64 availKiB = availableKiB(&totalKiB);
        const qint64 rss = residentBytes();
        if (rss > 0 && availKiB >= 0) {
            resident.store(rss, std::memory_order_relaxed);
            limit.store(forced > 0 ? forced : budgetFor(rss + (availKiB << 10)), std::memory_order_relaxed);
        }
    }
    return {resident.load(std::memory_order_relaxed), limit.load(std::memory_order_relaxed)};
}

// How much to let go of, if the program is over its budget: down to 85% of it, so that
// it is not at the edge again at once
inline qint64 excess(bool fresh = false) {
    const Budget b = budget(fresh);
    return b.budget > 0 && b.resident > b.budget ? b.resident - qint64(b.budget * 0.85) : 0;
}

// Close to the budget: time to stop reading ahead
inline bool nearBudget() {
    const Budget b = budget();
    return b.budget > 0 && b.resident > qint64(b.budget * 0.95);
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

// Time to stop reading ahead and warming cards: short of memory, or at the budget
inline bool tight() {
    return low() || nearBudget();
}

} // namespace memory
