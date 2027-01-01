// The language the host plays the game in (test_player_language.py writes the host's own functions, as the build edits
// them, into language_chosen.inc). Arguments: what jsrf.ini names (-1: nothing), whether the disc is a European one, the
// language of the Vita's settings as the game counts it, and the answer wanted. The host keeps its answer, so a run is
// one question.
#include <strings.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#define __vita__ 1
#define _stricmp strcasecmp

static struct { int language; } g_options;
static bool s_european;
static int s_vita, s_asked, s_depth;

static void ReadOptions() {}
extern "C" int HostDiscFileExists(const char * name);
extern "C" int jet2_player_language(void) { s_asked++; return s_vita; }

#include "language_chosen.inc"

// As host/files.cpp does it: the name is turned into the file's path first, and that asks for the language.
extern "C" int HostDiscFileExists(const char * name) {
	if (++s_depth > 4) {
		std::puts("language chosen: FAILED, the look for a file and the question for the language call each other");
		std::exit(1);
	}
	const std::string path = ItalianFile(name + 3);   // after "D:\"
	s_depth--;
	return s_european && !path.empty();
}

int main(int count, char ** arguments) {
	if (count != 5) return 2;
	g_options.language = std::atoi(arguments[1]);
	s_european = std::atoi(arguments[2]) != 0;
	s_vita = std::atoi(arguments[3]);
	const int wanted = std::atoi(arguments[4]), first = HostLanguageChosen(), second = HostLanguageChosen();
	if (first == wanted && second == wanted && s_asked <= 1) return 0;
	std::printf("language chosen: FAILED, ini %s, European %s, Vita %s: %d then %d, not %d; the Vita asked %d times\n",
		arguments[1], arguments[2], arguments[3], first, second, wanted, s_asked);
	return 1;
}
