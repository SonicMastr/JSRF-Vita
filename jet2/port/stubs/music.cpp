// Stand-in for the custom soundtrack (host/music.cpp): no songs. The PC launcher encodes them; the game's own radio
// plays.
#include <string>

// host/window.cpp:171-172: starts looking for songs when the setting is on.
void HostCustomMusicStart() {}
// host/files.cpp:133: the file behind D:\$custom\n, which only a listed song has.
std::wstring HostCustomMusicFile(int) { return L""; }

extern "C" {
// RoboyMenuFull.cpp:53-55 and CTrtADXStreamManagerXbox.cpp:78-80: mode 0 is off, and there are no songs.
int HostCustomMusicMode(void) { return 0; }
int HostCustomMusicCount(void) { return 0; }
int HostCustomMusicPath(int, char * path, int size) {
	if (size > 0) path[0] = 0;
	return 0;
}
// GarageMusicPage.cpp:29 shows an empty title on false.
int HostCustomMusicTitle(int, char * title, int size) {
	if (size > 0) title[0] = 0;
	return 0;
}
}
