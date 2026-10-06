// A spot's definition (graffiti.h): the stage's data stores the addresses of a definition's parts as offsets from the
// definition's start, and 0x0003EE20 turns them into addresses after the data is loaded.
#include "graffiti/graffiti.h"

namespace game::graffiti {
namespace {

// TEST ECX, ECX; JBE skip; ADD ECX, EAX: a zero offset means "no such part" and stays 0; any other wraps modulo 2^32.
void relocate(xmem::GuestAddr& part, xmem::GuestAddr base) {
    if (part != 0) part += base;
}

}  // namespace

// 0x0003EE20 (cdecl: the definition), called from 0x00026C02, in code Ghidra has no function for. The parts in the
// original's order: the slot definitions, the points, the planes, the matrix. The original leaves the definition's
// address in EAX; the caller pops the argument and overwrites EAX (0x00026C13) before reading it.
void relocate_definition(SpotDefinition* definition) {
    const xmem::GuestAddr base = xmem::guest(definition);
    relocate(definition->slots, base);
    relocate(definition->points, base);
    relocate(definition->planes, base);
    relocate(definition->matrix, base);
}

}  // namespace game::graffiti
