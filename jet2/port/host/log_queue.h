// Jet2's log lines, written by a low-priority thread: host/log.cpp wrote and flushed each on the calling thread, which
// on the PC's folder (host0:) costs the game milliseconds a line.
#pragma once

#include <stdio.h>

// A line for `file` (one Jet2 opened; it stays open), stamped with the seconds since the process started.
void jet2_log_queue(FILE * file, const char * line);
// Writes what is queued now, on the calling thread: before the process ends.
void jet2_log_queue_flush(void);
