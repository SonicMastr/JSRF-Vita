// Offline stand-in for the save kept on a server (host/sync.cpp): there is no server, so the save on the card is the
// save.

// host/device.cpp:1566, once a frame.
void HostSyncFrame() {}
// host/files.cpp:475: waits, before the game looks at its saves, for one another device made. Nothing to wait for.
void HostSyncGate() {}
