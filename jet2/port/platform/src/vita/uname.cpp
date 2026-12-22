// uname, which Jet2's log names the system with (host/log.cpp). VitaSDK's <sys/utsname.h> declares it without
// extern "C", so C++ callers look for the C++ name; defining it here with the header included gives exactly that.
#include <string.h>
#include <sys/utsname.h>

int uname(struct utsname* name) {
    memset(name, 0, sizeof *name);
    strcpy(name->sysname, "PSVita");
    strcpy(name->nodename, "vita");
    strcpy(name->machine, "armv7-a");
    return 0;
}
