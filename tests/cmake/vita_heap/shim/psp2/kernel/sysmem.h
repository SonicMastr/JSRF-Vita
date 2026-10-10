#pragma once
struct SceKernelFreeMemorySizeInfo { unsigned size; int size_user, size_cdram, size_phycont; };
int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo* info);
