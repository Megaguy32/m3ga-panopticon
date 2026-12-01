#include "profile.h"

#include <QCoreApplication>
#include <QDebug>
#include <QHash>
#include <QMutex>
#include <QThread>

#include <pthread.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace prof {
namespace {

struct Stat {
    qint64 calls = 0;
    qint64 total = 0; // ns
    qint64 worst = 0; // ns
    qint64 overFrame = 0;
};

struct Store {
    QMutex mutex;
    QElapsedTimer clock;
    qint64 periodStart = 0;
    std::map<std::string, std::map<std::string, Stat>> threads; // thread → duty → stat
};

Store &store() {
    static Store *s = [] {
        auto *s = new Store; // never destroyed: threads may still record at exit
        s->clock.start();
        return s;
    }();
    return *s;
}

thread_local Scope *t_current = nullptr;

std::string threadName() {
    if (QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        return "UI thread";
    }
    char name[32] = {};
    pthread_getname_np(pthread_self(), name, sizeof name);
    return name;
}

constexpr qint64 kFrameNs = 16'700'000;

} // namespace

bool enabled() {
    static const bool on = qEnvironmentVariableIntValue("PANOPTICON_PROFILE") > 0;
    return on;
}

Scope::Scope(const char *duty) {
    if (!enabled()) {
        return;
    }
    m_duty = duty;
    m_outer = t_current;
    t_current = this;
    m_start = store().clock.nsecsElapsed();
}

Scope::~Scope() {
    if (!m_duty) {
        return;
    }
    Store &s = store();
    const qint64 spent = s.clock.nsecsElapsed() - m_start;
    t_current = m_outer;
    if (m_outer) {
        m_outer->m_inner += spent;
    }
    const qint64 own = spent - m_inner;
    if (own > 30'000'000) {
        // On the same clock as Qt's own log lines (QT_MESSAGE_PATTERN %{time process})
        qInfo("PROFILE spike: %s took %.1f ms", m_duty, own / 1e6);
    }
    thread_local const std::string name = threadName();
    QMutexLocker lock(&s.mutex);
    Stat &stat = s.threads[name][m_duty];
    ++stat.calls;
    stat.total += own;
    stat.worst = std::max(stat.worst, own);
    stat.overFrame += own > kFrameNs ? 1 : 0;
}

void reset() {
    Store &s = store();
    QMutexLocker lock(&s.mutex);
    s.threads.clear();
    s.periodStart = s.clock.nsecsElapsed();
}

void report(const char *title) {
    if (!enabled()) {
        return;
    }
    Store &s = store();
    QMutexLocker lock(&s.mutex);
    const double period = (s.clock.nsecsElapsed() - s.periodStart) / 1e6;
    std::fprintf(stderr, "\nPROFILE %s: %.0f ms\n", title, period);
    std::fprintf(stderr, "  %-14s %-34s %7s %9s %7s %8s %7s\n", "thread", "duty", "calls", "total ms", "% time",
                 "worst ms", ">frame");
    for (const auto &[thread, duties] : s.threads) {
        std::vector<std::pair<std::string, Stat>> rows(duties.begin(), duties.end());
        std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.second.total > b.second.total; });
        for (const auto &[duty, st] : rows) {
            std::fprintf(stderr, "  %-14s %-34s %7lld %9.1f %6.1f%% %8.1f %7lld\n", thread.c_str(), duty.c_str(),
                         st.calls, st.total / 1e6, period > 0 ? 100.0 * st.total / 1e6 / period : 0.0,
                         st.worst / 1e6, st.overFrame);
        }
    }
    std::fflush(stderr);
}

} // namespace prof
