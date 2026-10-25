#pragma once
// The native model animation traversal at 0x0005E9B0 (308 original bytes).
// Authority: the M16 native-hierarchy spec and the original 0x0005E9B0..0x0005EAE3.
// The generated oracle and the full-state differential proof stay outside Git
// (they are game code); tests/native/test_model_walker.cpp runs this body with
// a fake call policy over hand-built graphs.
#include <game/recomp/cpu.h>
#include <xmem/thread_tag.h>

#include "pose_snapshot.h"
#include "snapshot_gate.h"

namespace native::model_walker {
// Calls supplies owned typed helpers, dynamic handlers and direct recursion.
// Preserve helper mappings and recursive-slot ownership throughout a walk.
// Normal native execution has no Cpu-observing write hook: unlike translated
// shadow GPRs, this implementation updates Cpu between call boundaries.
// direct<target,ret> pushes the original guest return; indirect_entry receives
// an already pushed return. No pose/cache lifetime assumption is made.
// `c` is restrict, as the translation's and task_walk.h's are: the Cpu is host memory, which no guest store reaches,
// so GCC need not reload its fields after each guest store (the calls still see and change it through `c`).
template<class Calls> void walk(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    // One DirectMemory, as billboard_group.h and task_walk.h use: the base read once, and no write-hook test at each
    // store. The free load32/store32 reread both globals after every guest store (GCC cannot prove a guest store
    // leaves them alone); on the device that reload preceded nearly every access (the p12 heavy Razor capture,
    // 2026-10-20). Precondition: no write observer, which the installer requires (g_write_hook null). These names
    // hide the free functions in this body only.
    const DirectMemory mem;
    [[maybe_unused]] const auto load8 = [&mem](uint32_t a) { return mem.load8(a); };
    [[maybe_unused]] const auto load32 = [&mem](uint32_t a) { return mem.load32(a); };
    [[maybe_unused]] const auto store32 = [&mem](uint32_t a, uint32_t v) { mem.store32(a, v); };
    // Spec M19-D8 step 3: on the overlapped draw thread the bone records and their three arrays are read as the update left them
    // (pose_snapshot.h); anywhere else, and with no copy, these return their argument.
    // On the draw thread the copies may still be being made; one thread-tag read for the whole walk, not one for each address.
    const bool on_draw = xmem::thread_tag() == xmem::kDrawThreadTag;
    if (on_draw) snapshot_gate_wait();
    const auto rebase = [on_draw](uint32_t address, uint32_t role) { return on_draw ? pose_snapshot_rebase_draw(address, role) : address; };
    // (The record is looked up once for each bone: the draw does not change the copy's flags, and the original's repeated loads of the
    // cursor's record read the same value.)
    auto push = [&](uint32_t value) { c.esp-=4; store32(c.esp,value); };
    auto pop = [&]() { const uint32_t value=load32(c.esp); c.esp+=4; return value; };

    // 5E9B0..5E9C6: the null path saves EBP only. Do not save the other
    // registers unconditionally: those stack bytes are observable stale residue.
    c.esp-=0x24;
    push(c.ebp);
    c.ebp=load32(c.esp+0x30);
    if(c.ebp) {
        push(c.ebx); push(c.esi);
        c.esi=load32(c.esp+0x3c);
        push(c.edi);
        do {
            // 5E9C7: retain the original loads before any helper; save the scale
            // table in the guest argument slot. Handlers/helpers can alias it.
            const uint32_t bone_record=rebase(load32(c.esi), 0);
            c.eax=bone_record;
            c.ebx=rebase(load32(c.eax+4), 1);
            c.edi=rebase(load32(c.eax+8), 2);
            c.eax=rebase(load32(c.eax+12), 3);
            store32(c.esp+0x3c,c.eax);
            Calls::template direct<0x1BA9C0,0x5E9DB>(c);
            c.ecx=c.ebp+0x14;
            Calls::template direct<0x1BAAA0,0x5E9E3>(c);

            c.ecx=bone_record;
            if(load8(c.ecx)&1) {
                c.eax=load32(c.esi+8);
                c.edx=load32(c.esi+12);
                c.eax+=c.eax*2;
                c.ecx=c.ebx+c.eax*4;
                c.eax=load32(c.esi+4);
                push(c.edx);
                c.edx=c.eax+c.eax*2;
                push(c.ecx);
                c.edx=c.ebx+c.edx*4;
                c.ecx=c.esp+0x24;
                Calls::template direct<0x14C8B0,0x5EA0A>(c);
                c.ecx=c.esp+0x1c;
                Calls::template direct<0x1BAAA0,0x5EA13>(c);
            }

            c.eax=bone_record;
            if(load8(c.eax)&0x10) {
                c.ecx=load32(c.esi+8);
                c.eax=load32(c.esi+4);
                c.edx=load32(c.esi+12);
                // 5EA23 is signed JG. Biasing the sign bit implements it without
                // a host signed-overflow assumption, including wrapped indices.
                const bool reverse=(c.eax^0x80000000u)>(c.ecx^0x80000000u);
                c.ecx+=c.ecx*2;
                c.ecx=c.edi+c.ecx*2;
                push(reverse?1:0);
                push(c.edx);
                c.edx=c.eax+c.eax*2;
                c.eax=c.esp+0x18;
                c.edx=c.edi+c.edx*2;
                push(c.eax);
                Calls::template direct<0x5D3B0,0x5EA44>(c);
                c.esp+=12;
                c.edx=0;
                c.ecx=c.esp+0x10;
                Calls::template direct<0x1BAC50,0x5EA52>(c);
            }

            c.ecx=bone_record;
            if(load8(c.ecx)&4) {
                c.edx=load32(c.esi+12);
                c.eax=load32(c.esi+8);
                c.ecx=load32(c.esp+0x3c);
                c.eax+=c.eax*2;
                push(c.edx);
                c.edx=c.ecx+c.eax*4;
                c.eax=load32(c.esi+4);
                c.eax+=c.eax*2;
                push(c.edx);
                c.edx=c.ecx+c.eax*4;
                c.ecx=c.esp+0x30;
                Calls::template direct<0x14C8B0,0x5EA7D>(c);
                c.ecx=c.esp+0x28;
                Calls::template direct<0x1BB270,0x5EA86>(c);
            }

            c.ecx=c.ebp+0x14;
            Calls::template direct<0x1BAAE0,0x5EA8E>(c);
            c.ecx=load32(c.ebp+8);
            c.edi=load32(c.esp+0x38);
            c.edx=load32(c.edi+0x20);
            c.ecx<<=6;
            c.ecx+=c.edx;
            Calls::template direct<0x1BA950,0x5EAA2>(c);

            if(load32(c.ebp)) {
                c.ecx=load32(c.esi+0x10);
                push(c.ebp); push(c.edi);
                // Generated native macro pushes before evaluating target. A table
                // slot can alias this return slot; do not load the target earlier.
                push(0x5EAB4);
                Calls::indirect_entry(c,load32(c.ecx*4+0x1FA1B0));
                c.esp+=8;
            }
            store32(c.esi,load32(c.esi)+16);
            c.eax=load32(c.ebp+0x64);
            if(c.eax) {
                push(c.esi); push(c.eax); push(c.edi);
                Calls::recurse(c,0x5EAC9,&walk<Calls>);
                c.esp+=12;
            }
            Calls::template direct<0x1BAA50,0x5EAD1>(c);
            c.ebp=load32(c.ebp+0x68);
        } while(c.ebp);
        c.edi=pop(); c.esi=pop(); c.ebx=pop();
    }
    c.ebp=pop();
    c.esp+=0x24;
    // Generated local TEST/CMP flags are never published to Cpu::eflags here.
    // Preserve changes made by helpers, all x87/XMM/MMX fields, and the original
    // bare RET. The cdecl caller, including 0005F0F0, removes the three arguments.
    c.returns_float=0;
    c.esp+=4;
}
}
