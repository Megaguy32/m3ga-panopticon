#pragma once

// A small built-in profiler for finding what holds up a thread. Off unless the
// environment sets PANOPTICON_PROFILE=1; then each timed duty records how often
// it ran, its total and worst time, and how often it took longer than a frame,
// and a table per thread is printed to stderr when the application quits.
//
// Times are exclusive: a duty timed inside another is not counted twice.
//
//     void PhotoGrid::reload() {
//         PANO_PROFILE("grid: reload");
//         ...

#include <QElapsedTimer>

namespace prof {

bool enabled();

class Scope {
public:
    explicit Scope(const char *duty);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

private:
    const char *m_duty = nullptr;
    Scope *m_outer = nullptr;
    qint64 m_start = 0;
    qint64 m_inner = 0; // time spent in nested duties
};

// Starts a measured period afresh, and prints the table of the period so far
void reset();
void report(const char *title);

} // namespace prof

#define PANO_PROFILE_CAT2(a, b) a##b
#define PANO_PROFILE_CAT(a, b) PANO_PROFILE_CAT2(a, b)
#define PANO_PROFILE(duty) ::prof::Scope PANO_PROFILE_CAT(panoProfile_, __LINE__)(duty)
