#pragma once
// The native attachment simulation: a hand-written body for 0x00015520..0x00015B9A (spec M16 native-hierarchy,
// "Native attachment simulation15520"; notes 2026-10-15-m16-attachment-simulation.md). It steps an object's attached
// chain of point records: their placement through the matrix stack, integration with random jitter, the chain and
// segment constraints between neighbouring records, the projections out of the object's spheres, and the history.
//
// The body follows the original instruction by instruction in the original's registers (the Cpu's, which the helpers
// see), with the guest stack frame, its padding, every original return address pushed before a helper call and every
// load and store in the original's order: records and bounds may alias earlier outputs. The guest base is resolved at
// every write, never cached (no DirectMemory). Local TEST/CMP/FCOM flags are never published to the Cpu; whatever the
// helpers change in it stays.
//
// Precondition: no write observer (game::recomp::g_write_hook is null) for the whole call; the installer checks it at
// startup (attachment_install.h). Calls::direct<Target, Return> pushes Return and runs the helper at Target, one of
// the nineteen selected math, matrix and RNG rows.
#include <game/recomp/cpu.h>
#include <game/recomp/ops.h>

#include <cstdint>
#include <cstring>

#if defined(_MSC_VER)
#define JSRF_ATTACHMENT_INLINE __forceinline
#else
#define JSRF_ATTACHMENT_INLINE inline __attribute__((always_inline))
#endif

namespace native::attachment {
namespace detail {
// A guest dword store with no observer to call: one unaligned little-endian memcpy at the base read now. Forced
// inline, as the qualified body's stores were: at -Os GCC otherwise outlines it.
JSRF_ATTACHMENT_INLINE void write32(uint32_t address, uint32_t value) {
    std::memcpy(xmem::host<uint8_t>(address), &value, sizeof value);
}
JSRF_ATTACHMENT_INLINE void push(game::recomp::Cpu& c, uint32_t value) {
    c.esp -= 4;
    write32(c.esp, value);
}
JSRF_ATTACHMENT_INLINE uint32_t pop(game::recomp::Cpu& c) {
    const uint32_t value = game::recomp::load32(c.esp);
    c.esp += 4;
    return value;
}
}  // namespace detail

template<class Calls> void run(game::recomp::Cpu& c) {
    using namespace game::recomp;
    using detail::push;
    using detail::pop;
    auto& eax=c.eax; auto& ecx=c.ecx; auto& edx=c.edx; auto& ebx=c.ebx;
    auto& esp=c.esp; auto& ebp=c.ebp; auto& esi=c.esi; auto& edi=c.edi;
    using detail::write32;
    // x87_compare's condition bits for the latest FCOM, which FNSTSW publishes into AX.
    uint16_t conditions=0;
    double x0=0, x1=0;

    // 15520: retain the aligned guest frame and its untouched padding.
    push(c,ebp); ebp=esp;
    esp&=0xffffffe0u;
    esp-=0x94;
    push(c,ebx); push(c,esi); esi=ecx; push(c,edi);
    ecx=esi+0x44;
    Calls::template direct<0x1BA950,0x15539>(c);
    eax=load32(esi+0x38);
    ecx=load32(eax+0x1c);
    ebx=0;
    bool more=ecx>ebx;
    write32(esp+0x10,ebx);

    // 15550..15634: descriptor stride 6C, state stride 5C. Every helper sees
    // the original Cpu and frame; outputs can alias later inputs and pointers.
    if(more) {
        edi=0;
        do {
            Calls::template direct<0x1BA9C0,0x15555>(c);
            ecx=load32(esi+0x38);
            edx=load32(ecx+8);
            ecx=edx+ebx+0x14;
            Calls::template direct<0x1BAAA0,0x15564>(c);
            eax=load32(esi+0x84);
            ecx=edi+eax+0x24;
            edx=0;
            Calls::template direct<0x1BAB20,0x15575>(c);
            ecx=load32(esi+0x84);
            eax=edi+ecx;
            edx=eax+0x3c;
            ecx=eax+0x30;
            Calls::template direct<0x1BAC00,0x15589>(c);
            edx=esi+0x18;
            ecx=esp+0x80;
            Calls::template direct<0x1BAC00,0x15598>(c);
            edx=esi+0x28;
            ecx=esp+0x90;
            Calls::template direct<0x1BAC00,0x155A7>(c);
            Calls::template direct<0x1BAA50,0x155AC>(c);
            if(load8(esi+0x114)&1) {
                // 155B5..15614: each component reloads the stream base.
                edx=load32(esi+0x84);
                ecx=load32(edi+edx+0x24);
                write32(edi+edx,ecx);
                eax=edi+edx;
                edx=load32(esi+0x84);
                ecx=load32(edi+edx+0x28);
                write32(edi+edx+4,ecx);
                eax=edi+edx;
                edx=load32(esi+0x84);
                ecx=load32(edi+edx+0x2c);
                write32(edi+edx+8,ecx);
                eax=edi+edx;
                edx=load32(esi+0x84);
                ecx=load32(edi+edx+0x24);
                eax=edi+edx;
                write32(eax+0xc,ecx);
                edx=load32(esi+0x84);
                ecx=load32(edi+edx+0x28);
                eax=edi+edx;
                write32(eax+0x10,ecx);
                edx=load32(esi+0x84);
                ecx=load32(edi+edx+0x2c);
                eax=edi+edx;
                write32(eax+0x14,ecx);
            }
            eax=load32(esp+0x10);
            edx=load32(esi+0x38);
            ecx=load32(edx+0x1c);
            ++eax; ebx+=0x6c; edi+=0x5c;
            more=eax<ecx;
            write32(esp+0x10,eax);
        } while(more);
        ebx=0;
    }

    // 15636: the reset path has its own register residue and pop/store order.
    eax=load32(esi+0x114);
    if(eax&1) {
        eax&=0xfffffffeu;
        write32(esi+0x114,eax);
        edi=pop(c);
        write32(esi+0x88,ebx);
        esi=pop(c); ebx=pop(c);
        esp=ebp; ebp=pop(c);
        c.returns_float=0; esp+=4;
        return;
    }

    // 15644: leading anchor. Read all three words before writing any.
    edi=load32(esi+0x84);
    eax=load32(edi+0x24);
    ecx=load32(edi+0x28);
    edx=load32(edi+0x2c);
    write32(edi,eax); write32(edi+4,ecx); write32(edi+8,edx);
    ecx=load32(esi+0x3c);
    ecx+=0x800;
    eax=ecx;
    write32(esp+0x18,eax);
    eax=load32(esi+0x110);
    edi+=0x5c;
    more=eax>ebx;
    write32(esi+0x3c,ecx);
    write32(esp+0xc,ebx);

    // 15682..158BF: integrate each group's moving records. The group anchor
    // consumes one record before the inner loop, even when its bound is <=1.
    if(more) {
        do {
            ecx=load32(edi+0x24);
            eax=load32(edi+0x2c);
            edx=load32(edi+0x28);
            write32(edi+8,eax); write32(edi,ecx); write32(edi+4,edx);
            ecx=load32(esi+0x10c);
            eax=1;
            edi+=0x5c;
            more=ecx>eax;
            write32(esp+0x14,eax);
            if(more) {
                ebx=edi+0x18;
                do {
                    x0=x87_f32(c,load32(ebx+4));
                    edx=ebx;
                    x0=x87_subtract(x0,x87_f32(c,load32(esi+4)));
                    x87_store_f32(c,ebx+4,x0);
                    ecx=load32(esi+8);
                    push(c,ecx); ecx=edi;
                    Calls::template direct<0x14C730,0x156C6>(c);
                    ecx=ebx;
                    Calls::template direct<0x14C6B0,0x156CD>(c);
                    x0=c.st0;
                    x87_store_f32(c,esp+0x10,x0);
                    Calls::template direct<0x14C2D0,0x156D6>(c);
                    x0=c.st0;
                    x0=x87_multiply(x0,x87_f32(c,load32(0x1c455c)));
                    push(c,ecx);
                    x87_store_f32(c,esp,x0);
                    Calls::template direct<0x14C690,0x156E5>(c);
                    ecx=load32(esp+0x1c);
                    ecx+=eax;
                    esp+=4;
                    write32(esp+0x18,ecx);
                    Calls::template direct<0x14C620,0x156F7>(c);
                    x0=c.st0;
                    x1=double(int32_t(load32(esp+0x14)));
                    edx=load32(esp+0x14);
                    if(edx&0x80000000u)
                        x1=x87_add(x1,x87_f32(c,load32(0x1c4558)));
                    eax=load32(esi+0x110);
                    x0=x87_multiply(x0,x1);
                    const bool multiple_groups=eax>1;
                    x0=x87_multiply(x0,x87_f32(c,load32(esi+0x10)));
                    x0=x87_multiply(x0,x87_f32(c,load32(esp+0x10)));
                    x0=x87_multiply(x0,x87_f32(c,load32(esp+0x10)));
                    x87_store_f32(c,esp+0x1c,x0);
                    if(multiple_groups) {
                        edx=ebx+0x38;
                        ecx=esp+0x30;
                        Calls::template direct<0x1BAC00,0x15731>(c);
                    } else {
                        // 15736: build a perpendicular direction. The x87
                        // comparisons take unordered through the nonzero arm.
                        edx=load32(ebx+0x20);
                        eax=load32(ebx+0x18);
                        ecx=load32(ebx+0x1c);
                        write32(esp+0x28,edx);
                        x0=x87_f32(c,load32(esp+0x28));
                        write32(esp+0x20,eax);
                        conditions=x87_compare(x0,x87_f32(c,load32(0x1c43d0)));
                        write32(esp+0x24,ecx);
                        x0=x87_f32(c,load32(esp+0x24));
                        eax=(eax&0xffff0000u)|x87_status_word(conditions,1,c.x87_status);
                        const bool use_z=parity((eax>>8)&0x44);
                        if(use_z) {
                            x0=x87_add(x0,x87_f32(c,load32(esp+0x20)));
                            write32(esp+0x30,0x3f800000);
                            x0=x87_divide(x0,x87_f32(c,load32(esp+0x28)));
                            x0=-x0;
                            x87_store_f32(c,esp+0x38,x0);
                            write32(esp+0x34,0x3f800000);
                        } else {
                            conditions=x87_compare(x0,x87_f32(c,load32(0x1c43d0)));
                            write32(esp+0x38,0x3f800000);
                            eax=(eax&0xffff0000u)|x87_status_word(conditions,0,c.x87_status);
                            const bool use_y=parity((eax>>8)&0x44);
                            if(use_y) {
                                x0=x87_f32(c,load32(esp+0x20));
                                write32(esp+0x30,0x3f800000);
                                x0=x87_add(x0,x87_f32(c,load32(esp+0x28)));
                                x0=x87_divide(x0,x87_f32(c,load32(esp+0x24)));
                                x0=-x0;
                                x87_store_f32(c,esp+0x34,x0);
                            } else {
                                x0=x87_f32(c,load32(esp+0x24));
                                x0=x87_add(x0,x87_f32(c,load32(esp+0x28)));
                                x0=x87_divide(x0,x87_f32(c,load32(esp+0x20)));
                                x0=-x0;
                                x87_store_f32(c,esp+0x30,x0);
                                write32(esp+0x34,0x3f800000);
                            }
                        }
                        edx=esp+0x30; ecx=esp+0x30;
                        Calls::template direct<0x14C410,0x157D0>(c);
                        eax=load32(esp+0x20);
                        ecx=load32(esp+0x24);
                        edx=load32(esp+0x28);
                        write32(esp+0x70,eax);
                        write32(esp+0x74,ecx);
                        write32(esp+0x78,edx);
                        Calls::template direct<0x14C2D0,0x157ED>(c);
                        x0=c.st0;
                        x0=x87_multiply(x0,x87_f32(c,load32(0x1c4554)));
                        push(c,ecx);
                        x87_store_f32(c,esp,x0);
                        Calls::template direct<0x14C690,0x157FC>(c);
                        esp+=4;
                        write32(esp+0x7c,eax);
                        Calls::template direct<0x1BAA00,0x15808>(c);
                        ecx=esp+0x70;
                        Calls::template direct<0x1BAC70,0x15811>(c);
                        edx=esp+0x30; ecx=esp+0x30;
                        Calls::template direct<0x1BAC00,0x1581E>(c);
                        Calls::template direct<0x1BAA50,0x15823>(c);
                    }
                    eax=load32(esp+0x1c);
                    push(c,eax); edx=esp+0x34; ecx=edi;
                    Calls::template direct<0x14C730,0x15833>(c);
                    push(c,edi); edx=ebx+0xc; ecx=esp+0x44;
                    Calls::template direct<0x14C4C0,0x15840>(c);
                    ecx=load32(esi+0xc);
                    push(c,ecx); edx=esp+0x44; ecx=edi;
                    Calls::template direct<0x14C730,0x1584F>(c);
                    eax=load32(esp+0xc);
                    bool endpoint=false;
                    if(eax==0) {
                        edx=esp+0x80;
                        endpoint=true;
                    } else {
                        edx=load32(esi+0x110);
                        --edx;
                        if(eax==edx) {
                            edx=esp+0x90;
                            endpoint=true;
                        }
                    }
                    if(endpoint) {
                        x0=x87_f32(c,load32(esp+0x10));
                        push(c,ecx);
                        x0=x87_multiply(x0,x87_f32(c,load32(esi+0x14)));
                        ecx=edi;
                        x87_store_f32(c,esp,x0);
                        Calls::template direct<0x14C730,0x15884>(c);
                    }
                    eax=load32(esp+0x14);
                    ecx=load32(esi+0x10c);
                    edi+=0x5c; ebx+=0x5c; ++eax;
                    more=eax<ecx;
                    write32(esp+0x14,eax);
                } while(more);
                eax=1; ebx=0;
            }
            ecx=load32(esp+0xc);
            edx=load32(esi+0x110);
            ++ecx;
            more=ecx<edx;
            write32(esp+0xc,ecx);
        } while(more);
    } else {
        eax=1;
    }

    // 158C6..15953: sequential preceding-record constraints. The DEC/JE
    // means K==0 wraps into work; do not replace the gate with K<=1.
    edi=load32(esi+0x84);
    ecx=load32(esi+0x110);
    edi+=0x5c;
    more=ecx>ebx;
    write32(esp+0xc,ebx);
    if(more) {
        do {
            ecx=load32(esi+0x10c);
            --ecx;
            const bool inner=ecx!=0;
            write32(esp+0x18,ebx);
            if(inner) {
                ebx=edi+0x5c;
                do {
                    push(c,edi); edx=ebx; ecx=esp+0x44;
                    Calls::template direct<0x14C4C0,0x158FC>(c);
                    x0=x87_f32(c,load32(ebx+0x48));
                    push(c,ecx);
                    x87_store_f32(c,esp,x0);
                    edx=esp+0x44; ecx=esp+0x44;
                    Calls::template direct<0x14C5C0,0x15910>(c);
                    edx=esp+0x40;
                    push(c,edx); edx=edi; ecx=ebx;
                    Calls::template direct<0x14C300,0x1591E>(c);
                    eax=load32(esp+0x18);
                    ecx=load32(esi+0x10c);
                    edi+=0x5c; ebx+=0x5c; ++eax; --ecx;
                    more=eax<ecx;
                    write32(esp+0x18,eax);
                } while(more);
                eax=1; ebx=0;
            }
            ecx=load32(esp+0xc);
            edx=load32(esi+0x110);
            edi+=0x5c; ++ecx;
            more=ecx<edx;
            write32(esp+0xc,ecx);
        } while(more);
    }

    // 15955..15A1C: neighboring groups. EAX carries the original inner start;
    // reloading K between the two corrections preserves aliased partner choice.
    edi=load32(esi+0x84);
    edx=load32(esi+0x110);
    edi+=0x5c; --edx;
    const bool neighboring_groups=edx!=0;
    write32(esp+0xc,ebx);
    if(neighboring_groups) {
        do {
            ecx=load32(esi+0x10c);
            edi+=0x5c;
            const bool inner=ecx>eax;
            ebx=eax;
            if(inner) {
                do {
                    edx=load32(esi+0x10c);
                    edx*=0x5c;
                    push(c,edi); edx+=edi; ecx=esp+0x44;
                    Calls::template direct<0x14C4C0,0x15998>(c);
                    edx=esp+0x40; ecx=esp+0x40;
                    Calls::template direct<0x14C460,0x159A5>(c);
                    x0=c.st0;
                    conditions=x87_compare(x0,x87_f32(c,load32(0x1c43d0)));
                    eax=(eax&0xffff0000u)|x87_status_word(conditions,1,c.x87_status);
                    if(parity((eax>>8)&0x44)) {
                        x0=x87_subtract(x0,x87_f32(c,load32(edi+0x4c)));
                        edx=esp+0x40; ecx=edi;
                        x0=x87_multiply(x0,x87_f32(c,load32(0x1c4550)));
                        x87_store_f32(c,esp+0x18,x0);
                        eax=load32(esp+0x18);
                        push(c,eax);
                        Calls::template direct<0x14C730,0x159CF>(c);
                        x0=x87_f32(c,load32(esp+0x18));
                        push(c,ecx);
                        x0=-x0;
                        ecx=load32(esi+0x10c);
                        x87_store_f32(c,esp,x0);
                        ecx*=0x5c;
                        ecx+=edi; edx=esp+0x44;
                        Calls::template direct<0x14C730,0x159ED>(c);
                    }
                    // 159EF's FSTP ST(0) only discards the local temporary.
                    eax=load32(esi+0x10c);
                    edi+=0x5c; ++ebx;
                    more=ebx<eax;
                } while(more);
                eax=1;
            }
            ecx=load32(esp+0xc);
            edx=load32(esi+0x110);
            ++ecx; --edx;
            more=ecx<edx;
            write32(esp+0xc,ecx);
        } while(more);
        ebx=0;
    }

    // 15A1E..15B27: entry-outermost projections. The inline entry cursor lives
    // in guest scratch; helpers can alias it, so retain its original reloads.
    more=load32(esi+0x88)>ebx;
    write32(esp+0x1c,ebx);
    if(more) {
        edx=esi+0x8c;
        write32(esp+0x10,edx);
        do {
            ecx=load32(esi+0x38);
            ebx=load32(ecx+8);
            edi=load32(esi+0x84);
            ecx=load32(esi+0x110);
            ebx+=0x6c; edi+=0x5c;
            more=ecx!=0;
            write32(esp+0xc,0);
            if(more) {
                do {
                    ecx=load32(esi+0x10c);
                    edi+=0x5c; ebx+=0x6c;
                    const bool inner=ecx>eax;
                    write32(esp+0x14,eax);
                    if(inner) {
                        do {
                            x0=x87_f32(c,load32(ebx+0x60));
                            ecx=edi;
                            x0=x87_add(x0,x87_f32(c,load32(edx+0xc)));
                            x87_store_f32(c,esp+0x18,x0);
                            Calls::template direct<0x14C530,0x15A95>(c);
                            x0=c.st0;
                            conditions=x87_compare(x0,x87_f32(c,load32(esp+0x18)));
                            eax=(eax&0xffff0000u)|x87_status_word(conditions,0,c.x87_status);
                            if(!parity((eax>>8)&5)) {
                                edx=load32(esp+0x10);
                                push(c,edx); edx=edi; ecx=esp+0x44;
                                Calls::template direct<0x14C4C0,0x15AB0>(c);
                                eax=load32(esp+0x18);
                                push(c,eax); edx=esp+0x44; ecx=esp+0x44;
                                Calls::template direct<0x14C5C0,0x15AC2>(c);
                                edx=load32(esp+0x10);
                                ecx=esp+0x40;
                                push(c,ecx); ecx=edi;
                                Calls::template direct<0x14C300,0x15AD2>(c);
                            }
                            eax=load32(esp+0x14);
                            ecx=load32(esi+0x10c);
                            edx=load32(esp+0x10);
                            edi+=0x5c; ebx+=0x6c; ++eax;
                            more=eax<ecx;
                            write32(esp+0x14,eax);
                        } while(more);
                        eax=1;
                    }
                    ecx=load32(esp+0xc);
                    ++ecx;
                    more=ecx<load32(esi+0x110);
                    write32(esp+0xc,ecx);
                } while(more);
            }
            ecx=load32(esp+0x1c);
            edi=load32(esi+0x88);
            ++ecx; edx+=0x10;
            more=ecx<edi;
            write32(esp+0x1c,ecx);
            write32(esp+0x10,edx);
        } while(more);
        ebx=0;
    }

    // 15B29: finalize delta/history using its independent descriptor count.
    edx=load32(esi+0x38);
    more=load32(edx+0x1c)>ebx;
    edi=load32(esi+0x84);
    write32(esp+0x10,ebx);
    if(more) {
        do {
            ebx=edi+0xc;
            push(c,ebx); ecx=edi+0x18; edx=edi;
            Calls::template direct<0x14C4C0,0x15B4E>(c);
            eax=load32(edi);
            ecx=load32(edi+4);
            edx=load32(edi+8);
            write32(ebx,eax);
            eax=load32(esp+0x10);
            write32(edi+0x10,ecx);
            write32(edi+0x14,edx);
            ecx=load32(esi+0x38);
            edx=load32(ecx+0x1c);
            edi+=0x5c; ++eax;
            more=eax<edx;
            write32(esp+0x10,eax);
        } while(more);
        write32(esi+0x88,0);
        edi=pop(c); esi=pop(c); ebx=pop(c);
    } else {
        // 15B8E: EDI is popped before the count clear on this path.
        edi=pop(c);
        write32(esi+0x88,ebx);
        esi=pop(c); ebx=pop(c);
    }
    esp=ebp; ebp=pop(c);
    c.returns_float=0; esp+=4;
    // Local TEST/CMP/FCOM flags never publish to Cpu; helper changes persist.
}
}  // namespace native::attachment

#undef JSRF_ATTACHMENT_INLINE
