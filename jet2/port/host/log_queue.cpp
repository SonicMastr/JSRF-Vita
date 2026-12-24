#include "log_queue.h"

#include <jet2_platform.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr SceUInt32 kWriteEveryUs = 200000;
constexpr size_t kMostQueued = 2000;   // lines; past it they are counted and dropped, never waited for

struct Line {
	FILE * file;
	std::string text;
};

// Nothing is freed while g_queue_mutex is held: a free on the game thread can wait for the Direct3D device thread
// (device/hooks.cpp jet2_memory_releasing), which logs through here. So the two vectors keep their room for
// kMostQueued lines and only change places.
std::mutex g_queue_mutex;   // guards g_lines and g_dropped
std::mutex g_write_mutex;   // held while writing, so that two flushes keep the order; taken before g_queue_mutex
std::vector<Line> g_lines;
std::vector<Line> g_writing;   // the one being written, under g_write_mutex
unsigned g_dropped;
bool g_file_lost;   // under g_write_mutex: see write_all

void write_all() {
	std::lock_guard<std::mutex> writing(g_write_mutex);
	unsigned dropped;
	{
		std::lock_guard<std::mutex> queue(g_queue_mutex);
		g_writing.swap(g_lines);
		dropped = g_dropped;
		g_dropped = 0;
	}
	if (g_writing.empty()) return;
	FILE * file = g_writing.back().file;
	if (!g_file_lost) {
		for (const Line & line : g_writing) fprintf(line.file, "%s\n", line.text.c_str());
		if (dropped) fprintf(file, "(%u lines dropped: the log could not keep up)\n", dropped);
		if (fflush(file) || ferror(file)) {
			// A suspend closes every file under ux0:, and a FILE cannot be opened again behind the game's back.
			// platform.log's can (platform/src/open_file.h), so the lines go on there, these included.
			g_file_lost = true;
			jet2::log_line("jet2.log cannot be written any more (closed by a suspend?): its lines follow here");
		}
	}
	if (g_file_lost)
		for (const Line & line : g_writing) jet2::log_line("%s", line.text.c_str());
	g_writing.clear();
}

int writer(SceSize, void *) {
	for (;;) {
		sceKernelDelayThread(kWriteEveryUs);
		write_all();
	}
}

// Before the first line is queued: room for every line there may be, so that neither vector grows while queueing.
void reserve_lines() {
	std::lock_guard<std::mutex> writing(g_write_mutex);
	std::lock_guard<std::mutex> queue(g_queue_mutex);
	g_lines.reserve(kMostQueued);
	g_writing.reserve(kMostQueued);
}

void start_writer() {
	reserve_lines();
	const jet2::Placement placement = jet2::placement_for(jet2::Role::LogWriter, jet2::cpu3_usable());
	const SceUID thread = sceKernelCreateThread("jet2 log lines", writer, placement.priority, 0x10000, 0,
	                                            static_cast<int>(placement.cpu_mask), nullptr);
	if (thread < 0) return;
	jet2::log_line("thread %u: jet2.log writer (host/log_queue.cpp), cpu mask 0x%x, priority %d", (unsigned)thread,
	               placement.cpu_mask, placement.priority);
	sceKernelStartThread(thread, 0, nullptr);
}

}  // namespace

void jet2_log_queue(FILE * file, const char * line) {
	static std::once_flag started;
	std::call_once(started, start_writer);
	char stamp[24];
	snprintf(stamp, sizeof stamp, "[%8.3f] ", sceKernelGetProcessTimeWide() / 1e6);
	Line queued{ file, std::string(stamp) + line };   // made, and after a drop freed, outside the lock
	std::lock_guard<std::mutex> queue(g_queue_mutex);
	if (g_lines.size() >= kMostQueued) {
		g_dropped++;
		return;
	}
	g_lines.push_back(std::move(queued));
}

void jet2_log_queue_flush(void) { write_all(); }
