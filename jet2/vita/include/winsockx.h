// Stands in for the XDK's winsockx.h, which xtl.h includes. The game uses no sockets, and the XDK's declarations
// (fd_set, timeval, select) collide with the C library's own.
#pragma once
