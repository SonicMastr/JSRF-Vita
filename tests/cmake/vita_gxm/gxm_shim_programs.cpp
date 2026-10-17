// The libgxm recording shim: programs, their parameters, and the shader patcher (plan Task 25; spec M17-D10, D11).
// Behaviour follows Sony's gxm/shader_patcher.h: programs are registered once, vertex and fragment programs are
// "found or created" with reference counts, buffer memory is allocated through the callback at register time and USSE
// memory at create time, and everything is freed when the count reaches zero or the program is unregistered.
#include <algorithm>

#include "gxm_shim_internal.h"

namespace shim {
namespace {
constexpr size_t kProgramAlignment = 16;     // the bank's note: sceGxmProgramCheck and the patcher need 16-byte alignment
constexpr unsigned kUsseAlignment = 16;      // SCE_GXM_USSE_ALIGNMENT (Sony's gxm/defs.h)
constexpr unsigned kMaxAttributes = SCE_GXM_MAX_VERTEX_ATTRIBUTES;
constexpr unsigned kMaxStreams = SCE_GXM_MAX_VERTEX_STREAMS;

bool has_magic(const SceGxmProgram* program) {
    static const uint8_t magic[4] = {'G', 'X', 'P', 0};
    return std::memcmp(program, magic, 4) == 0;
}

const ProgramModel* model_of(const SceGxmProgram* program) { return program_model(program); }

const ShimParameter* parameter_of(const SceGxmProgramParameter* parameter) {
    return reinterpret_cast<const ShimParameter*>(parameter);
}

std::string hex(const void* data, size_t bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i) {
        text.push_back(digits[p[i] >> 4]);
        text.push_back(digits[p[i] & 15]);
    }
    return text;
}

PatcherRec* find_patcher(const SceGxmShaderPatcher* patcher) {
    State& s = state();
    auto it = s.patchers.find(patcher);
    return it == s.patchers.end() ? nullptr : it->second.get();
}

RegisteredRec* find_registered(SceGxmShaderPatcherId id) {
    State& s = state();
    auto it = s.registered.find(id);
    return it == s.registered.end() ? nullptr : it->second;
}

PatchedRec* find_patched(const void* handle, bool fragment) {
    State& s = state();
    auto it = s.patched.find(handle);
    if (it == s.patched.end() || it->second->fragment != fragment) return nullptr;
    return it->second;
}

void* patcher_host_alloc(PatcherRec& patcher, unsigned bytes) {
    void* memory = patcher.params.hostAllocCallback(patcher.user_data, bytes);
    if (memory) patcher.host_bytes += bytes;
    return memory;
}

void patcher_host_free(PatcherRec& patcher, void* memory, unsigned bytes) {
    patcher.params.hostFreeCallback(patcher.user_data, memory);
    patcher.host_bytes -= bytes;
}

// Allocates the USSE code of a program. Returns an error code, or SCE_OK with *memory set (null when the patcher uses
// a fixed heap and no callback).
int patcher_usse_alloc(PatcherRec& patcher, bool fragment, unsigned bytes, void** memory) {
    *memory = nullptr;
    auto* callback = fragment ? patcher.params.fragmentUsseAllocCallback : patcher.params.vertexUsseAllocCallback;
    if (callback) {
        unsigned offset = 0;
        void* result = callback(patcher.user_data, bytes, &offset);
        if (!result) return fragment ? kShimErrorOutOfFragmentUsseMemory : kShimErrorOutOfVertexUsseMemory;
        if (reinterpret_cast<uintptr_t>(result) % kUsseAlignment != 0) {
            violation("shader patcher USSE allocation is not 16-byte aligned (SCE_GXM_USSE_ALIGNMENT)");
            return SCE_GXM_ERROR_INVALID_ALIGNMENT;
        }
        *memory = result;
    }
    (fragment ? patcher.fragment_usse_bytes : patcher.vertex_usse_bytes) += bytes;
    return SCE_OK;
}

void patcher_usse_free(PatcherRec& patcher, bool fragment, void* memory, unsigned bytes) {
    auto* callback = fragment ? patcher.params.fragmentUsseFreeCallback : patcher.params.vertexUsseFreeCallback;
    if (callback && memory) callback(patcher.user_data, memory);
    (fragment ? patcher.fragment_usse_bytes : patcher.vertex_usse_bytes) -= bytes;
}

void destroy_patched(PatchedRec* patched) {
    State& s = state();
    PatcherRec& patcher = *patched->patcher;
    patcher_usse_free(patcher, patched->fragment, patched->usse_mem, patched->usse_bytes);
    patcher_host_free(patcher, patched->host_mem, patched->host_bytes);
    if (patched->registered) --patched->registered->programs;
    patcher.cache.erase(patched->key);
    s.patched.erase(patched);
    s.patched_storage.erase(std::remove_if(s.patched_storage.begin(), s.patched_storage.end(),
                                           [&](const std::unique_ptr<PatchedRec>& p) { return p.get() == patched; }),
                            s.patched_storage.end());
}

// Allocates and records one patched program; returns the error code or SCE_OK with *out set.
int create_patched(PatcherRec& patcher, RegisteredRec* registered, bool fragment, const std::string& key,
                   unsigned stream_count, void** out) {
    State& s = state();
    auto cached = patcher.cache.find(key);
    if (cached != patcher.cache.end()) {
        ++cached->second->refs;     // "Finds or creates": the same program again is one more reference
        *out = cached->second;
        return SCE_OK;
    }
    const unsigned host_bytes = s.patcher_sizes.host_bytes;
    const unsigned usse_bytes = fragment ? s.patcher_sizes.fragment_usse_bytes : s.patcher_sizes.vertex_usse_bytes;
    void* host = patcher_host_alloc(patcher, host_bytes);
    if (!host) return kShimErrorOutOfHostMemory;
    void* usse = nullptr;
    const int usse_result = patcher_usse_alloc(patcher, fragment, usse_bytes, &usse);
    if (usse_result != SCE_OK) {
        patcher_host_free(patcher, host, host_bytes);
        return usse_result;
    }
    auto record = std::make_unique<PatchedRec>();
    record->fragment = fragment;
    record->patcher = &patcher;
    record->registered = registered;
    record->key = key;
    record->stream_count = stream_count;
    record->host_mem = host;
    record->host_bytes = host_bytes;
    record->usse_mem = usse;
    record->usse_bytes = usse_bytes;
    if (registered) ++registered->programs;
    PatchedRec* raw = record.get();
    patcher.cache[key] = raw;
    s.patched[raw] = raw;
    s.patched_storage.push_back(std::move(record));
    *out = raw;
    return SCE_OK;
}

int check_patcher_memory(const SceGxmShaderPatcherParams& params) {
    // Each pool is either a pair of callbacks or a fixed heap (SceGxmShaderPatcherParams).
    if (!params.hostAllocCallback || !params.hostFreeCallback) return SCE_GXM_ERROR_INVALID_POINTER;
    const bool buffer_ok = (params.bufferAllocCallback && params.bufferFreeCallback) || params.bufferMem;
    const bool vertex_ok = (params.vertexUsseAllocCallback && params.vertexUsseFreeCallback) || params.vertexUsseMem;
    const bool fragment_ok = (params.fragmentUsseAllocCallback && params.fragmentUsseFreeCallback) || params.fragmentUsseMem;
    return buffer_ok && vertex_ok && fragment_ok ? int(SCE_OK) : int(SCE_GXM_ERROR_INVALID_POINTER);
}

void unregister(PatcherRec& patcher, RegisteredRec* registered) {
    State& s = state();
    if (registered->buffer_mem && patcher.params.bufferFreeCallback)
        patcher.params.bufferFreeCallback(patcher.user_data, registered->buffer_mem);
    patcher.buffer_bytes -= registered->buffer_bytes;
    patcher_host_free(patcher, registered->host_mem, registered->host_bytes);
    s.registered.erase(registered);
    patcher.registered.erase(std::remove_if(patcher.registered.begin(), patcher.registered.end(),
                                            [&](const std::unique_ptr<RegisteredRec>& r) { return r.get() == registered; }),
                             patcher.registered.end());
}

bool blend_is_active(const SceGxmBlendInfo* blend) {
    return blend && (blend->colorMask != SCE_GXM_COLOR_MASK_ALL || blend->colorFunc != SCE_GXM_BLEND_FUNC_NONE ||
                     blend->alphaFunc != SCE_GXM_BLEND_FUNC_NONE);
}

// SDK graphics guide 4.6 and 11.3: "Before releasing, ensure the program is idle on both fronts: the GPU has finished
// using it (via notifications or sceGxmFinish) and it is no longer set on the context." The shim cannot tell which
// pending work uses which program, so any scene still in flight counts; sceGxmFinish (or the notifications completing)
// clears it.
void check_gpu_idle(const char* function) {
    State& s = state();
    if (!s.vertex_pending.empty() || !s.fragment_pending.empty())
        violation(std::string(function) + ": the GPU still has " + std::to_string(s.vertex_pending.size()) +
                  " vertex and " + std::to_string(s.fragment_pending.size()) + " fragment notification(s) pending");
}

void check_unbound(const char* function, const PatchedRec& patched, const void* program) {
    for (const auto& entry : state().contexts) {
        const ContextRec& context = entry.second;
        const void* bound = patched.fragment ? static_cast<const void*>(context.fragment_program)
                                             : static_cast<const void*>(context.vertex_program);
        if (bound == program) violation(std::string(function) + ": still set on a context");
    }
}

}  // namespace

namespace behavior {

// ---- programs ------------------------------------------------------------------------------------------------------

int sceGxmProgramCheck(const SceGxmProgram* program) {
    if (!program) return SCE_GXM_ERROR_INVALID_POINTER;
    // No initialization needed (spec M17-D10: the bank is checked before sceGxmInitialize).
    if (reinterpret_cast<uintptr_t>(program) % kProgramAlignment != 0) return SCE_GXM_ERROR_INVALID_ALIGNMENT;
    return has_magic(program) ? int(SCE_OK) : int(SCE_GXM_ERROR_INVALID_VALUE);
}

unsigned int sceGxmProgramGetSize(const SceGxmProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    return model ? model->spec.size_bytes : 0;
}

SceGxmProgramType sceGxmProgramGetType(const SceGxmProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    return model ? model->spec.type : SCE_GXM_VERTEX_PROGRAM;
}

SceBool sceGxmProgramIsDiscardUsed(const SceGxmProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    return model && model->spec.discard_used ? SCE_TRUE : SCE_FALSE;
}

SceBool sceGxmProgramIsDepthReplaceUsed(const SceGxmProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    return model && model->spec.depth_replace_used ? SCE_TRUE : SCE_FALSE;
}

SceBool sceGxmProgramIsSpriteCoordUsed(const SceGxmProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    return model && model->spec.sprite_coord_used ? SCE_TRUE : SCE_FALSE;
}

unsigned int sceGxmProgramGetDefaultUniformBufferSize(const SceGxmProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    return model ? model->spec.default_uniform_buffer_bytes : 0;
}

unsigned int sceGxmProgramGetParameterCount(const SceGxmProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    return model ? unsigned(model->parameters.size()) : 0;
}

const SceGxmProgramParameter* sceGxmProgramGetParameter(const SceGxmProgram* program, unsigned int index) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    if (!model || index >= model->parameters.size()) return nullptr;
    return reinterpret_cast<const SceGxmProgramParameter*>(model->parameters[index].get());
}

const SceGxmProgramParameter* sceGxmProgramFindParameterByName(const SceGxmProgram* program, const char* name) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    if (!model || !name) return nullptr;
    for (const auto& parameter : model->parameters)
        if (parameter->name == name) return reinterpret_cast<const SceGxmProgramParameter*>(parameter.get());
    return nullptr;
}

const SceGxmProgramParameter* sceGxmProgramFindParameterBySemantic(const SceGxmProgram* program,
                                                                    SceGxmParameterSemantic semantic, unsigned int index) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    if (!model) return nullptr;
    for (const auto& parameter : model->parameters)
        if (parameter->semantic == semantic && parameter->semantic_index == index)
            return reinterpret_cast<const SceGxmProgramParameter*>(parameter.get());
    return nullptr;
}

unsigned int sceGxmProgramParameterGetIndex(const SceGxmProgram* program, const SceGxmProgramParameter* parameter) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const ProgramModel* model = model_of(program);
    if (!model) return 0;
    for (size_t i = 0; i < model->parameters.size(); ++i)
        if (model->parameters[i].get() == parameter_of(parameter)) return unsigned(i);
    return 0;
}

SceGxmParameterCategory sceGxmProgramParameterGetCategory(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->category;
}
const char* sceGxmProgramParameterGetName(const SceGxmProgramParameter* parameter) { return parameter_of(parameter)->name.c_str(); }
SceGxmParameterSemantic sceGxmProgramParameterGetSemantic(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->semantic;
}
unsigned int sceGxmProgramParameterGetSemanticIndex(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->semantic_index;
}
SceGxmParameterType sceGxmProgramParameterGetType(const SceGxmProgramParameter* parameter) { return parameter_of(parameter)->type; }
unsigned int sceGxmProgramParameterGetComponentCount(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->component_count;
}
unsigned int sceGxmProgramParameterGetArraySize(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->array_size;
}
unsigned int sceGxmProgramParameterGetResourceIndex(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->resource_index;
}
unsigned int sceGxmProgramParameterGetContainerIndex(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->container_index;
}
SceBool sceGxmProgramParameterIsSamplerCube(const SceGxmProgramParameter* parameter) {
    return parameter_of(parameter)->sampler_cube ? SCE_TRUE : SCE_FALSE;
}

const SceGxmProgram* sceGxmFragmentProgramGetProgram(const SceGxmFragmentProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const PatchedRec* patched = find_patched(program, true);
    return patched && patched->registered ? patched->registered->program : nullptr;
}

const SceGxmProgram* sceGxmVertexProgramGetProgram(const SceGxmVertexProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const PatchedRec* patched = find_patched(program, false);
    return patched && patched->registered ? patched->registered->program : nullptr;
}

// ---- the shader patcher --------------------------------------------------------------------------------------------

int sceGxmShaderPatcherCreate(const SceGxmShaderPatcherParams* params, SceGxmShaderPatcher** out) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    if (!params || !out) return SCE_GXM_ERROR_INVALID_POINTER;
    const int checked = check_patcher_memory(*params);
    if (checked != SCE_OK) return checked;
    if (!params->bufferAllocCallback && !is_gpu_mapped(params->bufferMem, std::max<size_t>(params->bufferMemSize, 1)))
        violation("sceGxmShaderPatcherCreate: the fixed buffer memory is not mapped with sceGxmMapMemory");
    auto record = std::make_unique<PatcherRec>();
    record->params = *params;
    record->user_data = params->userData;
    void* handle = new_handle();
    s.patchers[handle] = std::move(record);
    *out = static_cast<SceGxmShaderPatcher*>(handle);
    return SCE_OK;
}

int sceGxmShaderPatcherSetUserData(SceGxmShaderPatcher* patcher, void* user_data) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    PatcherRec* record = find_patcher(patcher);
    if (!record) return SCE_GXM_ERROR_INVALID_POINTER;
    record->user_data = user_data;
    return SCE_OK;
}

void* sceGxmShaderPatcherGetUserData(SceGxmShaderPatcher* patcher) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    PatcherRec* record = find_patcher(patcher);
    return record ? record->user_data : nullptr;
}

int sceGxmShaderPatcherDestroy(SceGxmShaderPatcher* patcher) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    PatcherRec* record = find_patcher(patcher);
    if (!record) return SCE_GXM_ERROR_INVALID_POINTER;
    // "It is an error to destroy the shader patcher before all vertex and fragment programs have been released."
    if (!record->cache.empty()) return SCE_GXM_ERROR_PROGRAM_IN_USE;
    while (!record->registered.empty()) unregister(*record, record->registered.back().get());
    s.patchers.erase(patcher);
    free_handle(patcher);
    return SCE_OK;
}

int sceGxmShaderPatcherRegisterProgram(SceGxmShaderPatcher* patcher, const SceGxmProgram* program, SceGxmShaderPatcherId* id) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    PatcherRec* record = find_patcher(patcher);
    if (!record || !program || !id) return SCE_GXM_ERROR_INVALID_POINTER;
    const int checked = behavior::sceGxmProgramCheck(program);
    if (checked != SCE_OK) return checked;
    for (const auto& existing : record->registered)
        if (existing->program == program) violation("sceGxmShaderPatcherRegisterProgram: the program is registered twice (one ID per compiled program)");
    auto registered = std::make_unique<RegisteredRec>();
    registered->patcher = record;
    registered->program = program;
    registered->host_bytes = s.patcher_sizes.host_bytes;
    registered->host_mem = patcher_host_alloc(*record, registered->host_bytes);
    if (!registered->host_mem) return kShimErrorOutOfHostMemory;
    registered->buffer_bytes = s.patcher_sizes.buffer_bytes;
    if (registered->buffer_bytes != 0 && record->params.bufferAllocCallback) {
        registered->buffer_mem = record->params.bufferAllocCallback(record->user_data, registered->buffer_bytes);
        if (!registered->buffer_mem) {
            patcher_host_free(*record, registered->host_mem, registered->host_bytes);
            return kShimErrorOutOfBufferMemory;
        }
        if (reinterpret_cast<uintptr_t>(registered->buffer_mem) % 4 != 0) violation("shader patcher buffer allocation is not 4-byte aligned");
        if (!is_gpu_mapped(registered->buffer_mem, registered->buffer_bytes))
            violation("shader patcher buffer allocation is not in memory mapped with sceGxmMapMemory");
    }
    record->buffer_bytes += registered->buffer_bytes;
    RegisteredRec* raw = registered.get();
    s.registered[raw] = raw;
    record->registered.push_back(std::move(registered));
    *id = reinterpret_cast<SceGxmShaderPatcherId>(raw);
    return SCE_OK;
}

int sceGxmShaderPatcherUnregisterProgram(SceGxmShaderPatcher* patcher, SceGxmShaderPatcherId id) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    PatcherRec* record = find_patcher(patcher);
    RegisteredRec* registered = find_registered(id);
    if (!record || !registered || registered->patcher != record) return SCE_GXM_ERROR_INVALID_POINTER;
    if (registered->programs != 0) return SCE_GXM_ERROR_PROGRAM_IN_USE;
    check_gpu_idle("sceGxmShaderPatcherUnregisterProgram");   // the GPU may still read the GXP's constants and code
    unregister(*record, registered);
    return SCE_OK;
}

int sceGxmShaderPatcherForceUnregisterProgram(SceGxmShaderPatcher* patcher, SceGxmShaderPatcherId id) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    PatcherRec* record = find_patcher(patcher);
    RegisteredRec* registered = find_registered(id);
    if (!record || !registered || registered->patcher != record) return SCE_GXM_ERROR_INVALID_POINTER;
    std::vector<PatchedRec*> doomed;
    for (const auto& entry : s.patched)
        if (entry.second->registered == registered) doomed.push_back(entry.second);
    check_gpu_idle("sceGxmShaderPatcherForceUnregisterProgram");
    for (PatchedRec* patched : doomed) destroy_patched(patched);
    unregister(*record, registered);
    return SCE_OK;
}

const SceGxmProgram* sceGxmShaderPatcherGetProgramFromId(SceGxmShaderPatcherId id) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    RegisteredRec* registered = find_registered(id);
    return registered ? registered->program : nullptr;
}

int sceGxmShaderPatcherCreateVertexProgram(SceGxmShaderPatcher* patcher, SceGxmShaderPatcherId id,
                                           const SceGxmVertexAttribute* attributes, unsigned int attribute_count,
                                           const SceGxmVertexStream* streams, unsigned int stream_count,
                                           SceGxmVertexProgram** out) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    PatcherRec* record = find_patcher(patcher);
    RegisteredRec* registered = find_registered(id);
    if (!record || !registered || !attributes || !streams || !out) return SCE_GXM_ERROR_INVALID_POINTER;
    if (registered->patcher != record) return SCE_GXM_ERROR_INVALID_VALUE;
    const ProgramModel* model = model_of(registered->program);
    if (model && model->spec.type != SCE_GXM_VERTEX_PROGRAM) return SCE_GXM_ERROR_INVALID_VALUE;
    if (attribute_count > kMaxAttributes || stream_count > kMaxStreams) return SCE_GXM_ERROR_INVALID_VALUE;
    for (unsigned i = 0; i < attribute_count; ++i) {
        if (attributes[i].streamIndex >= stream_count || attributes[i].componentCount < 1 || attributes[i].componentCount > 4 ||
            attributes[i].format > SCE_GXM_ATTRIBUTE_FORMAT_UNTYPED)
            return SCE_GXM_ERROR_INVALID_VALUE;
    }
    const std::string key = "V:" + hex(&id, sizeof(id)) + ":" + hex(attributes, sizeof(SceGxmVertexAttribute) * attribute_count) +
                            ":" + hex(streams, sizeof(SceGxmVertexStream) * stream_count);
    void* created = nullptr;
    const int result = create_patched(*record, registered, false, key, stream_count, &created);
    if (result != SCE_OK) return result;
    *out = static_cast<SceGxmVertexProgram*>(created);
    return SCE_OK;
}

int sceGxmShaderPatcherCreateFragmentProgram(SceGxmShaderPatcher* patcher, SceGxmShaderPatcherId id,
                                             SceGxmOutputRegisterFormat output_format, SceGxmMultisampleMode msaa,
                                             const SceGxmBlendInfo* blend, const SceGxmProgram* vertex_program,
                                             SceGxmFragmentProgram** out) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    PatcherRec* record = find_patcher(patcher);
    RegisteredRec* registered = find_registered(id);
    if (!record || !registered || !out) return SCE_GXM_ERROR_INVALID_POINTER;
    if (registered->patcher != record) return SCE_GXM_ERROR_INVALID_VALUE;
    const ProgramModel* model = model_of(registered->program);
    if (model && model->spec.type != SCE_GXM_FRAGMENT_PROGRAM) return SCE_GXM_ERROR_INVALID_VALUE;
    // "Blending/masking is only supported for the output register formats UCHAR4 or HALF4."
    if (blend_is_active(blend) && output_format != SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4 &&
        output_format != SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4)
        return SCE_GXM_ERROR_UNSUPPORTED;
    const std::string key = "F:" + hex(&id, sizeof(id)) + ":" + std::to_string(int(output_format)) + ":" +
                            std::to_string(int(msaa)) + ":" + (blend ? hex(blend, sizeof(*blend)) : std::string("none")) +
                            ":" + hex(&vertex_program, sizeof(vertex_program));
    void* created = nullptr;
    const int result = create_patched(*record, registered, true, key, 0, &created);
    if (result != SCE_OK) return result;
    *out = static_cast<SceGxmFragmentProgram*>(created);
    return SCE_OK;
}

int sceGxmShaderPatcherCreateMaskUpdateFragmentProgram(SceGxmShaderPatcher* patcher, SceGxmFragmentProgram** out) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    PatcherRec* record = find_patcher(patcher);
    if (!record || !out) return SCE_GXM_ERROR_INVALID_POINTER;
    void* created = nullptr;
    const int result = create_patched(*record, nullptr, true, "MASK", 0, &created);
    if (result != SCE_OK) return result;
    *out = static_cast<SceGxmFragmentProgram*>(created);
    return SCE_OK;
}

namespace {
int add_ref(SceGxmShaderPatcher* patcher, const void* program, bool fragment) {
    PatcherRec* record = find_patcher(patcher);
    if (!record || !program) return SCE_GXM_ERROR_INVALID_POINTER;
    PatchedRec* patched = find_patched(program, fragment);
    if (!patched || patched->patcher != record) return SCE_GXM_ERROR_INVALID_VALUE;   // "not in the cache"
    ++patched->refs;
    return SCE_OK;
}

int release(SceGxmShaderPatcher* patcher, const void* program, bool fragment) {
    PatcherRec* record = find_patcher(patcher);
    if (!record || !program) return SCE_GXM_ERROR_INVALID_POINTER;
    PatchedRec* patched = find_patched(program, fragment);
    if (!patched || patched->patcher != record) return SCE_GXM_ERROR_INVALID_VALUE;
    // Only the release that frees the program is checked: a count above one leaves it alive for its other owners.
    if (patched->refs == 1) {
        const char* function = fragment ? "sceGxmShaderPatcherReleaseFragmentProgram" : "sceGxmShaderPatcherReleaseVertexProgram";
        check_gpu_idle(function);
        check_unbound(function, *patched, program);
    }
    if (--patched->refs == 0) destroy_patched(patched);
    return SCE_OK;
}

int ref_count(const SceGxmShaderPatcher* patcher, const void* program, bool fragment, unsigned int* count) {
    PatcherRec* record = find_patcher(patcher);
    if (!record || !program || !count) return SCE_GXM_ERROR_INVALID_POINTER;
    PatchedRec* patched = find_patched(program, fragment);
    if (!patched || patched->patcher != record) return SCE_GXM_ERROR_INVALID_VALUE;
    *count = patched->refs;
    return SCE_OK;
}
}  // namespace

int sceGxmShaderPatcherAddRefVertexProgram(SceGxmShaderPatcher* patcher, SceGxmVertexProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return add_ref(patcher, program, false);
}
int sceGxmShaderPatcherAddRefFragmentProgram(SceGxmShaderPatcher* patcher, SceGxmFragmentProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return add_ref(patcher, program, true);
}
int sceGxmShaderPatcherGetVertexProgramRefCount(SceGxmShaderPatcher* patcher, SceGxmVertexProgram* program, unsigned int* count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return ref_count(patcher, program, false, count);
}
int sceGxmShaderPatcherGetFragmentProgramRefCount(SceGxmShaderPatcher* patcher, SceGxmFragmentProgram* program, unsigned int* count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return ref_count(patcher, program, true, count);
}
int sceGxmShaderPatcherReleaseVertexProgram(SceGxmShaderPatcher* patcher, SceGxmVertexProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return release(patcher, program, false);
}
int sceGxmShaderPatcherReleaseFragmentProgram(SceGxmShaderPatcher* patcher, SceGxmFragmentProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return release(patcher, program, true);
}

unsigned int sceGxmShaderPatcherGetHostMemAllocated(const SceGxmShaderPatcher* patcher) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const PatcherRec* record = find_patcher(patcher);
    return record ? record->host_bytes : 0;
}
unsigned int sceGxmShaderPatcherGetBufferMemAllocated(const SceGxmShaderPatcher* patcher) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const PatcherRec* record = find_patcher(patcher);
    return record ? record->buffer_bytes : 0;
}
unsigned int sceGxmShaderPatcherGetVertexUsseMemAllocated(const SceGxmShaderPatcher* patcher) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const PatcherRec* record = find_patcher(patcher);
    return record ? record->vertex_usse_bytes : 0;
}
unsigned int sceGxmShaderPatcherGetFragmentUsseMemAllocated(const SceGxmShaderPatcher* patcher) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const PatcherRec* record = find_patcher(patcher);
    return record ? record->fragment_usse_bytes : 0;
}

}  // namespace behavior

const ProgramModel* program_model(const SceGxmProgram* program) {
    State& s = state();
    auto it = s.programs.find(program);
    if (it != s.programs.end()) return &it->second;
    if (!program || !has_magic(program)) return nullptr;
    uint32_t id = 0;
    std::memcpy(&id, reinterpret_cast<const uint8_t*>(program) + 4, sizeof id);
    const auto spec = s.content_models.find(id);
    if (spec == s.content_models.end()) return nullptr;
    ProgramModel& model = s.programs[program];
    model.spec = spec->second;
    model.spec.size_bytes = std::max(model.spec.size_bytes, 16u);
    for (const ShimParameter& parameter : spec->second.parameters)
        model.parameters.push_back(std::make_unique<ShimParameter>(parameter));
    return &model;
}

}  // namespace shim

using namespace shim;

void shim_define_program_by_id(uint32_t id, const ShimProgramSpec& spec) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    state().content_models[id] = spec;
}

const SceGxmProgram* shim_make_program(const ShimProgramSpec& spec) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    const size_t size = std::max<size_t>(spec.size_bytes, 16);
    std::unique_ptr<uint8_t[]> storage(new uint8_t[size + kProgramAlignment]());
    uint8_t* aligned = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(storage.get()) + kProgramAlignment - 1) /
                                                   kProgramAlignment * kProgramAlignment);
    aligned[0] = 'G';
    aligned[1] = 'X';
    aligned[2] = 'P';
    aligned[3] = 0;
    const SceGxmProgram* program = reinterpret_cast<const SceGxmProgram*>(aligned);
    ProgramModel& model = s.programs[program];
    model.spec = spec;
    model.spec.size_bytes = unsigned(size);
    for (const ShimParameter& parameter : spec.parameters) model.parameters.push_back(std::make_unique<ShimParameter>(parameter));
    s.program_storage.push_back(std::move(storage));
    return program;
}

const SceGxmProgram* shim_make_plain_program(size_t size) {
    ShimProgramSpec spec;
    spec.size_bytes = unsigned(size);
    return shim_make_program(spec);
}

void shim_set_patcher_sizes(const ShimPatcherSizes& sizes) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    state().patcher_sizes = sizes;
}

size_t shim_live(ShimObject kind) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    switch (kind) {
        case ShimObject::Context: return s.contexts.size();
        case ShimObject::RenderTarget: return s.render_targets.size();
        case ShimObject::SyncObject: return s.sync_objects.size();
        case ShimObject::ShaderPatcher: return s.patchers.size();
        case ShimObject::VertexProgram: {
            size_t count = 0;
            for (const auto& entry : s.patched) count += !entry.second->fragment;
            return count;
        }
        case ShimObject::FragmentProgram: {
            size_t count = 0;
            for (const auto& entry : s.patched) count += entry.second->fragment;
            return count;
        }
        case ShimObject::RegisteredProgram: return s.registered.size();
    }
    return 0;
}
