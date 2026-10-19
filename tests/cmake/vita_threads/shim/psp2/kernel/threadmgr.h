#pragma once
// The subset of VitaSDK's psp2/kernel/threadmgr.h that libs/xplat/src/vita/thread_placed.cpp uses, with the SDK's
// declarations (psp2common/kernel/threadmgr.h, psp2/kernel/threadmgr/thread.h). test_threads.cpp records the calls.
#include <cstdint>

using SceUID = int;
using SceSize = unsigned int;
using SceUInt = unsigned int;
using SceKernelThreadEntry = int (*)(SceSize args, void* argp);
struct SceKernelThreadOptParam;

SceUID sceKernelCreateThread(const char* name, SceKernelThreadEntry entry, int initPriority, SceSize stackSize,
                             SceUInt attr, int cpuAffinityMask, const SceKernelThreadOptParam* option);
int sceKernelStartThread(SceUID thid, SceSize arglen, void* argp);
int sceKernelWaitThreadEnd(SceUID thid, int* stat, SceUInt* timeout);
int sceKernelDeleteThread(SceUID thid);
int sceKernelExitDeleteThread(int status);
int sceKernelChangeThreadPriority(SceUID thid, int priority);
