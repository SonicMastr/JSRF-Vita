#pragma once
#include <game/recomp/cpu.h>
namespace native::material_record {
// The whole 323-byte 0x0005C840. Fixed owned push/translate/point/pop mappings, normal
// native execution without a Cpu-observing hook. All other calls stay dynamic.
// Calls pushes returns for direct/dynamic calls; indirect_entry receives one
// already pushed. tail uses the caller's existing return, never another CALL.
// `c` is restrict, as the translation's and task_walk.h's are: the Cpu is host memory, which no guest store reaches,
// so GCC need not reload its fields after each guest store (the calls still see and change it through `c`).
template<class Calls> void draw(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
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
    auto push=[&](uint32_t value){c.esp-=4;store32(c.esp,value);};
    auto pop=[&](){const uint32_t value=load32(c.esp);c.esp+=4;return value;};
    c.esp-=0x20;
    push(c.edi);
    c.edi=load32(c.esp+0x2C);
    c.eax=load32(c.edi+0x54);
    c.ecx=load32(c.edi+0x58);
    c.edx=load32(c.edi+0x5C);
    store32(c.esp+4,c.eax);
    c.eax=load32(c.edi+0x60);
    store32(c.esp+8,c.ecx);
    store32(c.esp+0xC,c.edx);
    c.edx=c.esp+4;
    c.ecx=c.esp+4;
    store32(c.esp+0x10,c.eax);
    Calls::template direct<0x1BAB20,0x5C871>(c);
    c.eax=load32(0x251D6C);
    c.ecx=load32(c.eax);
    c.edx=c.esp+4;
    push(c.edx);push(c.eax);push(0x5C884);
    Calls::indirect_entry(c,load32(c.ecx+0x9C));
    if(c.eax) {
        // 5C88C: ESI is saved only on the accepted path; EBX/EBP only for a
        // nonempty loop. The differing stale stack bytes are observable.
        push(c.esi);
        c.esi=load32(c.edi+0xC);
        Calls::template direct<0x1BA9C0,0x5C895>(c);
        c.ecx=c.edi+0x14;
        Calls::template direct<0x1BAAA0,0x5C89D>(c);
        c.eax=load32(c.edi+0x10);
        store32(c.esp+0x30,0);
        if(c.eax!=0) {
            push(c.ebx);
            c.ebx=load32(c.esp+0x30);
            push(c.ebp);
            bool more;
            do {
                c.eax=load32(c.esi+0x1C);
                bool visible=true;
                if(c.eax) {
                    c.ecx=load32(c.eax);
                    store32(c.esp+0x20,c.ecx);
                    c.edx=load32(c.eax+4);
                    store32(c.esp+0x24,c.edx);
                    c.ecx=load32(c.eax+8);
                    store32(c.esp+0x28,c.ecx);
                    c.edx=load32(c.eax+0xC);
                    store32(c.esp+0x2C,c.edx);
                    c.edx=c.esp+0x20;
                    c.ecx=c.esp+0x20;
                    Calls::template direct<0x1BAB20,0x5C8E5>(c);
                    c.eax=load32(0x251D6C);
                    c.ecx=load32(c.eax);
                    c.edx=c.esp+0x20;
                    push(c.edx);push(c.eax);push(0x5C8F8);
                    Calls::indirect_entry(c,load32(c.ecx+0x9C));
                    visible=c.eax!=0;
                }
                if(visible) {
                    store32(0x251D40,load32(0x251D40)+1);
                    c.eax=load32(c.esi+0xC);
                    push(c.eax);c.ecx=c.ebx;
                    Calls::dynamic(c,0x476C0,0x5C90D);
                    if(load32(0x251D54)!=c.eax) {
                        // 5C915..5C942: three resource queries can return distinct
                        // values and mutate pointers. Retain each reload and
                        // the table captured BEFORE the third query.
                        c.ecx=load32(c.esi+0xC);
                        push(c.ecx);c.ecx=c.ebx;
                        Calls::dynamic(c,0x476C0,0x5C920);
                        c.edx=load32(0x251D6C);
                        store32(0x251D54,c.eax);
                        c.eax=load32(c.esi+0xC);
                        c.ebp=load32(c.edx);
                        push(c.eax);c.ecx=c.ebx;
                        Calls::dynamic(c,0x476C0,0x5C938);
                        c.ecx=load32(0x251D6C);
                        push(c.eax);push(0);push(c.ecx);push(0x5C948);
                        Calls::indirect_entry(c,load32(c.ebp+0x144));
                    }
                    c.ecx=load32(c.esi+4);
                    c.eax=load32(c.ebx+4);
                    c.edx=load32(c.eax);
                    push(c.ecx);
                    c.ecx=load32(c.esi);
                    push(c.ecx);
                    c.ecx=load32(c.edi);
                    push(c.ecx);push(c.eax);push(0x5C95B);
                    Calls::indirect_entry(c,load32(c.edx+0x58));
                }
                c.eax=load32(c.esp+0x38);
                c.ecx=load32(c.edi+0x10);
                ++c.eax;
                c.esi+=0x20;
                more=c.eax<c.ecx; // 5C966/JB is unsigned, including wrapped count.
                store32(c.esp+0x38,c.eax);
            } while(more);
            c.ebp=pop();c.ebx=pop();
        }
        c.esi=pop();c.edi=pop();c.esp+=0x20;
        c.returns_float=0;
        Calls::template tail<0x1BAA50>(c);
        return;
    }
    c.edi=pop();c.esp+=0x20;
    c.returns_float=0;c.esp+=4;
}
}
