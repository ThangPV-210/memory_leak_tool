#pragma once

namespace mlt::runtime {

// True when mlt_watch started this program, or a parent of it.
bool is_watch_requested();
// Starts the thread that sends stats and scans to mlt_watch; does nothing without its pipe. Call it
// once, outside the loader lock.
void start_watch_collector();
// Call it before the process ends, however often: ExitProcess must not kill the thread while it
// holds a shard lock, or the exit report is lost. All calls together wait for a limited time.
void stop_watch_collector();
// Runs in every thread that ends. The process ends with the exit code of its last thread, which the
// thread for mlt_watch must pass on when it outlives all others.
void note_thread_end();

}  // namespace mlt::runtime
