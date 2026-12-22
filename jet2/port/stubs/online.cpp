// Offline stand-in for Jet2's online world (host/online.cpp): the world is not available on this system. Every query
// answers what Jet2's own callers take for "not connected" or "nobody there"; every command does nothing. Comments
// name the callers in the Jet2 clone that rely on each answer.
//
// The structures (GhostState, Choice of host/netwire.h) are only passed through, so they are not defined here.
#include <string.h>

struct GhostState;
struct Choice;

extern "C" {

// ---- the connection ----

// 0 off (2 and 3 connecting and connected, 5 failed). GangWar.cpp:161/174/176 and start.cpp:401/450 test == 3.
int HostNetState(void) { return 0; }
// NetLobby.cpp:80 hides the Online entry, start.cpp:194 goes on offline.
int HostNetOnlineAvailable(void) { return 0; }
// start.cpp:194, NetLobby.cpp:135/155: without a name there is nothing to connect.
int HostNetHasName(void) { return 0; }
void HostNetConnect(void) {}
// host/device.cpp:962, files.cpp:693, sdlwindow.cpp:294: tells the server the player has gone.
void HostNetCancel(void) {}
// start.cpp:210, NetLobby.cpp:144/271: the lobby's line of text and state; empty, off.
int HostNetLobby(char * text, int size) {
	if (size > 0) text[0] = 0;
	return 0;
}
// ActMan.cpp:150 draws the join code only when this is true.
int HostNetCode(char * text, int size) {
	if (size > 0) text[0] = 0;
	return 0;
}

// ---- the player's name and personas ----

void HostNetNameEntry(int) {}
int HostNetNameText(char * text, int size) {
	if (size > 0) text[0] = 0;
	return 0;
}
int HostNetNameKey(void) { return 0; }
int HostNetNameDone(void) { return 0; }
int HostNetPersona(void) { return 0; }
void HostNetPersonaFirst(int) {}
void HostNetPersonaPick(int) {}
// start.cpp:222 and NetLobby.cpp:64 loop while this is true.
int HostNetPersonas(int, int *, int *, int *, int *) { return 0; }
void HostNetRemember(int) {}
// start.cpp:156/202: nothing was remembered.
int HostNetRemembered(int *, int *) { return 0; }

// ---- keyboard and chat ----

// sdlwindow.cpp:312 sends a key on to the game when this is false.
int HostNetKey(unsigned, unsigned long long) { return 0; }
// input.cpp:113/114/196 take the pads while this is false.
int HostNetTyping(void) { return 0; }
void HostNetChatGo(int) {}
// ActMan.cpp:113: 0 is no line there.
int HostNetChatLine(int, char * text, int size, float * alpha) {
	if (size > 0) text[0] = 0;
	*alpha = 0;
	return 0;
}
// ActMan.cpp:217: 0 is no name on the line.
int HostNetChatName(int, unsigned *) { return 0; }
void HostNetChatScroll(float) {}
// ActMan.cpp:191: no chat is up, nothing asked or new.
int HostNetChatUp(int * asked, int * fresh) {
	*asked = 0;
	*fresh = 0;
	return 0;
}
// ActMan.cpp:159: nothing to announce.
int HostNetAnnounce(char * text, int size, float * alpha) {
	if (size > 0) text[0] = 0;
	*alpha = 0;
	return 0;
}

// ---- gangs, reputation and the shop (all of it only of the online world) ----

int HostNetGang(void) { return 0; }
int HostNetGangCharacter(void) { return 0; }   // GangWar.cpp:174 asks only when the state is 3
void HostNetJoinGang(int) {}
unsigned HostGangColour(int) { return 0; }
const char * HostGangName(int, int) { return ""; }
int HostGangOfTag(int) { return 0; }
int HostGangSignature(int, int) { return 0; }
// GangWar.cpp:76-77 and CPinPanel.cpp:29: false, and the shares are zero.
int HostNetGangShare(int, float share[4]) {
	memset(share, 0, 4 * sizeof *share);
	return 0;
}
// -1 is "no value": GangWar.cpp:62 and NetGhost.cpp:336 draw no figures then.
int HostNetCash(void) { return -1; }
int HostNetReputation(int) { return -1; }
int HostNetGhostCash(int) { return -1; }
int HostNetOneCharacter(void) { return 0; }
// Jet2 answers "owned" when not connected, so nothing of the single-player game is locked (GangWar.cpp:151/161/176,
// NetGraffiti.cpp:259, start.cpp:156).
int HostNetOwnsTag(int) { return 1; }
int HostNetOwnsCharacter(int) { return 1; }
int HostNetCharacterGang(int) { return 0; }   // GangWar.cpp:163: no gang's own
int HostNetTagPrice(int) { return 0; }
int HostNetCharacterPrice(int) { return 0; }
void HostNetBuy(int, int) {}

// ---- graffiti shared between players ----

// NetGraffiti.cpp:103/258: 0 is "not online", which turns the whole of it off.
int HostNetGraffitiId(void) { return 0; }
int HostNetGraffitiKept(Choice *) { return 0; }
void HostNetGraffitiMine(int, const Choice *, const void * const *) {}
int HostNetGraffitiOf(int, Choice *) { return 0; }
void HostNetGraffitiOwners(int, int owner[10]) { memset(owner, 0, 10 * sizeof *owner); }
int HostNetGraffitiPicture(int, unsigned long long, void *) { return 0; }
void HostNetGraffitiSpray(int, int) {}
// NetGraffiti.cpp:248 uses a test's tag when this is 0 or more.
int HostNetTestTag(int) { return -1; }
int HostNetTestCustom(void) { return 0; }

// ---- the other players ----

int HostNetCityPlayers(int) { return 0; }   // NetGhost.cpp:378: no ghosts to place
void HostNetGhostSend(const GhostState *) {}
// NetGhost.cpp:106/117/127: false, there is no such ghost.
int HostNetGhostGet(int, GhostState *) { return 0; }
int HostNetGhostName(int, char * text, int size) {
	if (size > 0) text[0] = 0;
	return 0;
}
int HostNetGhostIsBot(int) { return 0; }
unsigned HostNetGhostColour(int) { return 0xFFFFFF; }

// ---- items in the world ----

void HostNetItemTaken(int, int) {}
void HostNetItemAt(int, const float *, int) {}
int HostNetItemNext(int *, int *, float *, int *) { return 0; }   // NetItems.cpp:192 loops while nonzero

// ---- events: races and tag games ----

// NetRace.cpp:266/543: phase 0, no event. The outputs are still written, as the callers read them.
int HostNetEvent(int * mission, float * left, int * racers, int * me) {
	*mission = 0;
	*left = 0;
	*racers = 0;
	*me = -1;
	return 0;
}
int HostNetEventBet(int *, int *, int *) { return 0; }   // NetRace.cpp:583
int HostNetEventClock(double *) { return 0; }             // NetRace.cpp:87
int HostNetEventGrid(void) { return 0; }
void HostNetEventJoin(void) {}
void HostNetEventLeave(void) {}
int HostNetEventKind(void) { return 0; }
int HostNetEventLaps(void) { return 1; }                  // NetRace.cpp:505 indexes with laps - 1
int HostNetEventRank(int, int, float) { return 1; }
void HostNetEventRun(int, int, unsigned) {}
void HostNetEventTitle(char * text, int size) {
	if (size > 0) text[0] = 0;
}
int HostNetEventRacer(int, char * name, int size, int *, unsigned *) {   // NetRace.cpp:559/662 stop on false
	if (size > 0) name[0] = 0;
	return 0;
}
unsigned HostNetEventRacerColour(int) { return 0xFFFFFF; }
int HostNetInEvent(void) { return 0; }
int HostNetSpectating(void) { return 0; }                 // NetRace.cpp:351
int HostNetWatch(int) { return -1; }                      // NetRace.cpp:154/548: nobody watched
int HostNetTeleport(void) { return -1; }                  // NetRace.cpp:122: nowhere to go
int HostNetFollow(int *) { return 0; }                    // start.cpp:234, NetLobby.cpp:120
int HostNetTrack(int) { return 0; }                       // NetDoors.cpp:1257/1288
int HostNetTagHolds(void) { return 0; }                   // CMission.cpp:2757/3692: leaving the stage is allowed
int HostNetTagTarget(int) { return 0; }
int HostNetTagLeft(int) { return -1; }                    // NetGhost.cpp:492
void HostNetTagged(int, float, float) {}
int HostNetTagMine(int *, int *, int *) { return 0; }     // NetRace.cpp:195/635
int HostNetTagRacer(int, int *, int *) { return 0; }

}
