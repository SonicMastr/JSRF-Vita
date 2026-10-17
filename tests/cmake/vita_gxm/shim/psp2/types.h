// The base types of VitaSDK's <psp2/types.h> (through <psp2common/types.h>) that the libgxm recording shim's other
// headers use, with the SDK's names and definitions. Hand-written: the generated headers include it.
// VitaSDK's headers (vita-headers) are MIT-licensed, Copyright 2017 vitasdk: see shim/LICENSE-vita-headers.md.
#ifndef JSRF_VITA_GXM_SHIM_PSP2_TYPES_H
#define JSRF_VITA_GXM_SHIM_PSP2_TYPES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t SceUInt32;
typedef unsigned int SceSize;
typedef int SceBool;
enum {
    SCE_FALSE,
    SCE_TRUE
};
typedef int SceUID;

#define SCE_OK (0)

#ifdef __cplusplus
}
#endif

#endif
