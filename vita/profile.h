#pragma once
#include <string>
namespace uc {
// Why and where the guest's main thread spends its time ("profile" in bench.txt). Needs taiHEN with libperf.skprx (CPU counters) and CapUnlocker.skprx (reading another
// thread's registers); without them the run goes on and the log says what is missing.
void vita_profile_start(const char* samples_path);
void vita_profile_this_thread();        // on the thread to measure
void vita_profile_retrace();            // on any thread, once per retrace: the 32-bit counters would wrap within a game second
std::string vita_profile_line();        // the last game second's counters; also changes to the next set of events
void vita_profile_leave();              // before the measured thread ends: a thread suspended while it exits may never finish
void vita_profile_stop();
void vita_pgo_write(const char* path);  // the branch counts of a UC_VITA_PGO=generate build (pgo.cpp); nothing in others
}
