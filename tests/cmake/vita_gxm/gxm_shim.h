// The libgxm recording shim's test interface (plan Task 25; spec M17-D1 to D5, D13, D14).
//
// The shim stands in for libSceGxm, SceDisplay, SceSysmem and SceSysmodule on a desktop: the M17 Vita core
// (libs/rhi/src/gxm/m17/vita/) includes <psp2/gxm.h> and friends from shim/psp2/ (the SDK's names, types and constant values,
// generated from the installed VitaSDK; shim_api.txt lists them) and links the wrappers in gxm_shim_wrappers.cpp.
// Every call is recorded as a GxmCall, returns a plausible success value, and is checked against the rules the libgxm
// documentation (Sony's gxm/*.h) states. A rule the core breaks is recorded as a violation (shim_violations()) and,
// where the documentation names an error code, returned as that code.
//
// What is modelled, and what is not:
//  - Memory: sceKernelAllocMemBlock hands out host memory (filled with a pattern so a missing clear shows), with
//    the Vita's block granularities (CDRAM 256 KiB, physically contiguous 1 MiB, other 4 KiB) and budgets.
//    sceGxmMapMemory and the USSE variants check alignment and that a range is mapped once.
//  - Notifications: the region is 512 zeroed words. A scene's or transfer's notification is queued and written only
//    when a test calls shim_complete_vertex / shim_complete_fragment (or sceGxmFinish runs). sceGxmNotificationWait
//    spins until *address == value, as libgxm documents, so a test sees a wait.
//  - The display queue: entries wait until the test (or sceGxmDisplayQueueFinish, or a full queue) runs the callback.
//    The callback runs on the pumping thread with in_display_callback set; a libgxm context or wait call made there
//    fails with SCE_GXM_ERROR_INVALID_THREAD, as libgxm documents.
//  - The shader patcher: registered programs, "finds or creates" caching with reference counts, and the allocation
//    callbacks the SDK says run at register (buffer) and create (USSE) time.
//  - Not modelled: any GPU work. Programs have the contents shim_make_program gives them; the shim never executes one.
//
// Threads: every shim call takes one lock; shim_calls() returns the live vector and must be read only while no other
// thread is calling the shim (join the render thread first). shim_calls_snapshot() copies under the lock.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/error.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/sysmodule.h>

// One recorded call. Arguments are widened to 64 bits: a pointer is its address, an integer or enum is sign- or
// zero-extended by its own type, and a float is its IEEE bit pattern (shim_float_bits / shim_arg_float).
struct GxmBlob {
    size_t arg = 0;                 // the argument index the bytes were read through
    std::vector<uint8_t> bytes;     // a copy taken at call time: a struct, an array, or a NUL-terminated string
};

struct GxmCall {
    std::string name;
    std::vector<uint64_t> args;
    std::vector<GxmBlob> blobs;     // pointed-to data for const struct, array and string arguments
    uint32_t thread = 0;            // 1 for the first thread that called the shim since the last reset, then 2, 3, ...
    bool in_display_callback = false;
    bool failed_by_injection = false;
};

const std::vector<GxmCall>& shim_calls();
std::vector<GxmCall> shim_calls_snapshot();

// Clears all recorded state: calls, injected failures, notifications, objects, memory (freed), mappings, modules and
// violations, and every option back to its default. Call it first in each test.
void shim_reset();

// Reading a recorded call.
const GxmBlob* shim_blob(const GxmCall& call, size_t arg);
float shim_arg_float(const GxmCall& call, size_t arg);
uint32_t shim_float_bits(float value);
// The index of the first call named `name` at or after `from`, or SIZE_MAX.
size_t shim_find(const char* name, size_t from = 0);
size_t shim_count(const char* name);

// The next calls of `name` return `result` instead of running (see GxmCall::failed_by_injection). The call is still
// recorded. `skip` matching calls pass through first; `times` of them then fail (UINT32_MAX: every later one).
// A void function ignores the result.
void shim_fail(const char* name, int64_t result, uint32_t skip = 0, uint32_t times = 1);

// Rules the core broke, one text each, in the order they happened.
std::vector<std::string> shim_violations();

// Notifications (spec M17-D5). The serial is the notification value the core submitted. Completing a serial also
// completes every earlier submission of that kind, as the GPU does in order; the return value is how many were written
// (0 when no queued notification has that value). Transfers are queued with the fragment notifications.
size_t shim_complete_vertex(uint32_t serial);
size_t shim_complete_fragment(uint32_t serial);
size_t shim_complete_all();
size_t shim_pending_vertex();
size_t shim_pending_fragment();
// sceGxmNotificationWait: threads inside it now, calls entered since reset, and two options.
unsigned shim_waiting();
unsigned shim_wait_calls();
// When true a wait completes the matching queued notification itself instead of spinning (single-threaded tests).
void shim_set_auto_complete_on_wait(bool enable);
// A wait that nobody completes gives up after this long with SCE_GXM_ERROR_DRIVER and a violation. Default 10 s.
void shim_set_wait_timeout_ms(uint32_t milliseconds);

// The display queue (spec M17-D13). Runs up to `max_entries` pending callbacks on the calling thread; returns how
// many ran. sceGxmDisplayQueueFinish runs all of them.
size_t shim_pump_display_queue(size_t max_entries = SIZE_MAX);
size_t shim_display_pending();

// Sony's gxm/error.h values that VitaSDK's SceGxmErrorCode lacks (VitaSDK's SCE_GXM_ERROR_INVALID_TEXTURE, 0x805B0018, is
// Sony's SCE_GXM_ERROR_INVALID_THREAD; Sony's SCE_GXM_ERROR_INVALID_TEXTURE is 0x805B0020).
constexpr int kShimErrorInvalidThread = static_cast<int>(0x805B0018u);
constexpr int kShimErrorInvalidTexture = static_cast<int>(0x805B0020u);
constexpr int kShimErrorOutOfHostMemory = static_cast<int>(0x805B0021u);
constexpr int kShimErrorOutOfBufferMemory = static_cast<int>(0x805B0022u);
constexpr int kShimErrorOutOfVertexUsseMemory = static_cast<int>(0x805B0023u);
constexpr int kShimErrorOutOfFragmentUsseMemory = static_cast<int>(0x805B0024u);
constexpr int kShimErrorInvalidPrimitiveType = static_cast<int>(0x805B0025u);
constexpr int kShimErrorInvalidMapping = static_cast<int>(0x805B0026u);
constexpr int kShimErrorBufferOverrun = static_cast<int>(0x805B002Eu);
// The notification region's size, Sony's SCE_GXM_NOTIFICATION_COUNT (gxm/init.h).
constexpr unsigned kShimNotificationCount = 512;

// Memory (spec M17-D3). Budgets default to the Vita's: CDRAM 112 MiB, physically contiguous 26 MiB, other 512 MiB.
enum class ShimMemory { Cdram, PhysicallyContiguous, User };
void shim_set_memory_budget(ShimMemory kind, size_t bytes);
size_t shim_memory_in_use(ShimMemory kind);
size_t shim_memblock_count();
// The byte new blocks are filled with (default 0xCD), so a core that forgets to clear a buffer shows it.
void shim_set_memory_fill(uint8_t value);
struct ShimMapping {
    const void* base = nullptr;
    size_t size = 0;
    const char* kind = "";  // "gpu", "vertex usse" or "fragment usse"
};
std::vector<ShimMapping> shim_mappings();
bool shim_memblock_is_mapped(SceUID block);
// The memblock a pointer lies in, or -1.
SceUID shim_memblock_of(const void* address);

// Objects the core created and has not destroyed (spec M17-D2 teardown).
enum class ShimObject { Context, RenderTarget, SyncObject, ShaderPatcher, VertexProgram, FragmentProgram, RegisteredProgram };
size_t shim_live(ShimObject kind);

// The patcher's allocation callbacks (see SceGxmShaderPatcherParams): sizes the shim asks for, and the counters
// sceGxmShaderPatcherGet*MemAllocated report.
struct ShimPatcherSizes {
    unsigned host_bytes = 128;
    unsigned vertex_usse_bytes = 256;
    unsigned fragment_usse_bytes = 512;
    unsigned buffer_bytes = 0;      // 0: a registered program asks for no buffer memory
};
void shim_set_patcher_sizes(const ShimPatcherSizes& sizes);

// Fake programs. A real GXP (from psp2cgc) needs only its "GXP\0" magic and 16-byte alignment to pass
// sceGxmProgramCheck; its parameters are not modelled. A program made here also answers the parameter queries.
struct ShimParameter {
    std::string name;
    SceGxmParameterCategory category = SCE_GXM_PARAMETER_CATEGORY_UNIFORM;
    SceGxmParameterType type = SCE_GXM_PARAMETER_TYPE_F32;
    unsigned component_count = 4;
    unsigned array_size = 0;
    unsigned resource_index = 0;    // a uniform's offset in 32-bit words from the default uniform buffer's start
    SceGxmParameterSemantic semantic = SCE_GXM_PARAMETER_SEMANTIC_NONE;
    unsigned semantic_index = 0;
    unsigned container_index = 0;
    bool sampler_cube = false;
};
struct ShimProgramSpec {
    SceGxmProgramType type = SCE_GXM_VERTEX_PROGRAM;
    unsigned size_bytes = 64;       // what sceGxmProgramGetSize returns; at least 16
    unsigned default_uniform_buffer_bytes = 0;
    bool discard_used = false;
    bool depth_replace_used = false;
    bool sprite_coord_used = false;
    bool writes_point_size = true;  // a vertex program that outputs PSIZE; sceGxmDraw refuses POINTS without it
    std::vector<ShimParameter> parameters;
};
// The program stays valid until shim_reset.
const SceGxmProgram* shim_make_program(const ShimProgramSpec& spec);
// Gives every program whose bytes are "GXP\0" followed by this id (a little-endian uint32) the model `spec`, wherever it
// lives. For a bank that is copied into a memory block the test cannot see before the code under test creates the device
// (the gxm renderer reads a bank file): the test writes the id into each fake GXP and defines the models up front.
void shim_define_program_by_id(uint32_t id, const ShimProgramSpec& spec);
// A "GXP\0" buffer of `size` bytes at a 16-byte aligned address, for a test that needs only sceGxmProgramCheck.
const SceGxmProgram* shim_make_plain_program(size_t size);
