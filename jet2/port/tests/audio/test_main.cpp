// The audio tests' entry point, and the log lines of the interpreter and of the engine. They are only printed with
// JSRF_AUDIO_LOG=1: the random tests make the engines complain about unknown words on purpose.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include <doctest.h>

#include "gp_engine.h"

static bool Verbose() {
	const char * v = getenv("JSRF_AUDIO_LOG");
	return v && atoi(v);
}

void HostLog(const char * format, ...) {
	if (!Verbose()) return;
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
	fputc('\n', stderr);
}

namespace jet2audio {
void GpLogLine(const char * line) {
	if (Verbose()) fprintf(stderr, "%s\n", line);
}
}  // namespace jet2audio
