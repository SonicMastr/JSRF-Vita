#include "log_queue.h"

#include <jet2_platform.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr SceUInt32 kWriteEveryUs = 200000;
constexpr size_t kMostQueued = 2000;   // lines; past it they are counted and dropped, never waited for

struct Line {
	FILE * file;
	std::string text;
};

std::mutex g_queue_mutex;   // guards g_lines and g_dropped
std::mutex g_write_mutex;   // held while writing, so that two flushes keep the order; taken before g_queue_mutex
std::vector<Line> g_lines;
unsigned g_dropped;

void write_all() {
	std::lock_guard<std::mutex> writing(g_write_mutex);
	std::vector<Line> lines;
	unsigned dropped;
	{
		std::lock_guard<std::mutex> queue(g_queue_mutex);
		lines.swap(g_lines);
		dropped = g_dropped;
		g_dropped = 0;
	}
	if (lines.empty()) return;
	for (const Line & line : lines) fprintf(line.file, "%s\n", line.text.c_str());
	if (dropped) fprintf(lines.back().file, "(%u lines dropped: the log could not keep up)\n", dropped);
	fflush(lines.back().file);
}

int writer(SceSize, void *) {
	for (;;) {
		sceKernelDelayThread(kWriteEveryUs);
		write_all();
	}
}

void start_writer() {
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
	std::lock_guard<std::mutex> queue(g_queue_mutex);
	if (g_lines.size() >= kMostQueued) {
		g_dropped++;
		return;
	}
	g_lines.push_back({ file, std::string(stamp) + line });
}

void jet2_log_queue_flush(void) { write_all(); }
