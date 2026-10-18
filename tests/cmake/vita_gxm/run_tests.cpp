// The libgxm recording shim's tests (plan Task 25), and the home of the Phase 5 tasks' shim assertions (Tasks 26-31).
//
// The first test compiles an empty renderer translation unit against the shim (the plan's step 1). The rest check the
// shim itself: that it records, fails on request, simulates notifications and the display queue, enforces the SDK's
// documented rules, and that a whole session through it runs clean.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "empty_renderer.h"
#include "gxm_shim.h"
#include "gxm_test.h"
#include "gxm_test_session.h"

namespace {
int code(int value) { return value; }
int code(SceGxmErrorCode value) { return static_cast<int>(value); }
int code(SceKernelErrorCode value) { return static_cast<int>(value); }

bool contains(const std::vector<std::string>& lines, const char* needle) {
    for (const std::string& line : lines)
        if (line.find(needle) != std::string::npos) return true;
    return false;
}

std::string describe(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) text += "\n  " + line;
    return text;
}

void require_clean() {
    const std::vector<std::string> violations = shim_violations();
    require(violations.empty(), "the shim recorded violations:" + describe(violations));
}
}  // namespace

// ---- the plan's first test ---------------------------------------------------------------------------------------

GXM_TEST("an empty renderer translation unit compiles and links against the shim") {
    shim_reset();
    require(empty_renderer::display_buffer_bytes() == 960u * 544u * 4u, "the empty renderer computed a display buffer size");
    require(shim_calls().empty(), "an empty renderer calls no libgxm function");
    require_clean();
}

// ---- recording ---------------------------------------------------------------------------------------------------

GXM_TEST("every declared function has a wrapper with a distinct address") {
    struct Entry {
        const char* name;
        void (*address)();
    };
    static const Entry entries[] = {
#define SHIM_FUNCTION(name) {#name, reinterpret_cast<void (*)()>(&name)},
#include "gxm_shim_functions.inc"
#undef SHIM_FUNCTION
    };
    const size_t count = sizeof(entries) / sizeof(entries[0]);
    require(count >= 190, "the function list has the expected size, got " + std::to_string(count));
    for (size_t i = 0; i < count; ++i) {
        require(entries[i].address != nullptr, std::string(entries[i].name) + " has an address");
        for (size_t j = i + 1; j < count; ++j) require(entries[i].address != entries[j].address, std::string(entries[i].name) + " is distinct");
    }
}

GXM_TEST("a call is recorded with its name, widened arguments and pointed-to data") {
    shim_reset();
    SceGxmInitializeParams params{};
    params.flags = SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2;
    params.displayQueueMaxPendingCount = 3;
    params.displayQueueCallback = &Session::display_callback;
    params.displayQueueCallbackDataSize = sizeof(SessionDisplayData);
    params.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    require(sceGxmInitialize(&params) == SCE_OK, "sceGxmInitialize succeeds");
    require(shim_calls().size() == 1, "one call recorded");
    const GxmCall& call = shim_calls()[0];
    require(call.name == "sceGxmInitialize", "the call's name");
    require(call.args.size() == 1 && call.args[0] == uint64_t(reinterpret_cast<uintptr_t>(&params)), "a pointer is its address");
    const GxmBlob* blob = shim_blob(call, 0);
    require(blob && blob->bytes.size() == sizeof(params), "the params struct is copied at call time");
    SceGxmInitializeParams copy;
    std::memcpy(&copy, blob->bytes.data(), sizeof(copy));
    require(copy.flags == 0x00020000u && copy.displayQueueMaxPendingCount == 3, "the copy holds the flag (spec M17-D14)");
    require(call.thread == 1 && !call.in_display_callback && !call.failed_by_injection, "thread tag and flags");
    require(sceGxmInitialize(&params) == code(SCE_GXM_ERROR_ALREADY_INITIALIZED), "initializing twice is refused");
    require(shim_count("sceGxmInitialize") == 2 && shim_find("sceGxmInitialize", 1) == 1, "shim_count and shim_find");
    require(shim_find("sceGxmTerminate") == SIZE_MAX, "an absent call is not found");
}

GXM_TEST("float arguments are recorded as their bit patterns") {
    shim_reset();
    SceGxmDepthStencilSurface surface;
    sceGxmDepthStencilSurfaceInitDisabled(&surface);
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&surface, 0.25f);
    const GxmCall& call = shim_calls().back();
    require(call.name == "sceGxmDepthStencilSurfaceSetBackgroundDepth", "recorded");
    require(call.args[1] == shim_float_bits(0.25f) && shim_arg_float(call, 1) == 0.25f, "the float's bits, and back");
    require(sceGxmDepthStencilSurfaceGetBackgroundDepth(&surface) == 0.25f, "the behaviour stores it");
}

GXM_TEST("a string argument is copied with its terminating NUL") {
    shim_reset();
    const SceUID block = sceKernelAllocMemBlock("pool name", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 256 * 1024, nullptr);
    require(block >= 0, "allocated");
    const GxmBlob* name = shim_blob(shim_calls()[0], 0);
    require(name && std::string(reinterpret_cast<const char*>(name->bytes.data())) == "pool name" && name->bytes.back() == 0,
            "the name");
    require(shim_calls()[0].args[2] == 256 * 1024, "size argument");
}

GXM_TEST("failures are injected by name, after a skip, for a number of calls") {
    shim_reset();
    shim_fail("sceKernelAllocMemBlock", code(SCE_KERNEL_ERROR_NO_MEMORY), 1, 2);
    const SceKernelMemBlockType type = SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
    const SceUID first = sceKernelAllocMemBlock("a", type, 256 * 1024, nullptr);
    const int second = sceKernelAllocMemBlock("b", type, 256 * 1024, nullptr);
    const int third = sceKernelAllocMemBlock("c", type, 256 * 1024, nullptr);
    const SceUID fourth = sceKernelAllocMemBlock("d", type, 256 * 1024, nullptr);
    require(first >= 0 && fourth >= 0, "the call before the skip and the call after the failures succeed");
    require(second == code(SCE_KERNEL_ERROR_NO_MEMORY) && third == code(SCE_KERNEL_ERROR_NO_MEMORY), "two calls fail");
    require(shim_count("sceKernelAllocMemBlock") == 4, "every call is recorded, failed or not");
    require(!shim_calls()[0].failed_by_injection && shim_calls()[1].failed_by_injection && shim_calls()[2].failed_by_injection &&
                !shim_calls()[3].failed_by_injection,
            "the injected calls are marked");
    require(shim_memblock_count() == 2, "an injected failure runs no behaviour: no block for the failed calls");

    shim_reset();
    shim_fail("sceGxmInitialize", code(SCE_GXM_ERROR_DRIVER));
    SceGxmInitializeParams params{};
    params.displayQueueMaxPendingCount = 3;
    params.displayQueueCallback = &Session::display_callback;
    params.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    require(sceGxmInitialize(&params) == code(SCE_GXM_ERROR_DRIVER), "the injected code is returned");
    require(sceGxmGetNotificationRegion() == nullptr, "libgxm was not initialized by the failed call");
    require(sceGxmInitialize(&params) == SCE_OK, "the next call runs");
}

GXM_TEST("reset clears calls, failures, memory and violations") {
    shim_reset();
    shim_fail("sceGxmTerminate", 1, 0, UINT32_MAX);
    sceKernelAllocMemBlock("x", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 100, nullptr);   // a bad size: a violation
    require(!shim_violations().empty() && shim_memblock_count() == 0, "a violation, no block");
    shim_reset();
    require(shim_calls().empty() && shim_violations().empty(), "cleared");
    require(sceGxmTerminate() == code(SCE_GXM_ERROR_UNINITIALIZED), "the persistent failure is gone");
}

// ---- notifications and the display queue --------------------------------------------------------------------------

namespace {
// Runs one scene that submits `serial` as its fragment (and, when asked, vertex) notification.
void submit_scene(Session& session, SceGxmColorSurface* color, SceGxmDepthStencilSurface* depth, uint32_t serial,
                  bool with_vertex) {
    volatile unsigned int* region = sceGxmGetNotificationRegion();
    SceGxmNotification vertex{region + 1, serial};
    SceGxmNotification fragment{region + 2, serial};
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, nullptr, color, depth) == SCE_OK, "begin scene");
    require(sceGxmEndScene(session.context, with_vertex ? &vertex : nullptr, &fragment) == SCE_OK, "end scene");
}

void make_surfaces(Session& session, SceGxmColorSurface* color, SceGxmDepthStencilSurface* depth) {
    require(sceGxmColorSurfaceInit(color, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                   SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 640, 480, 640,
                                   session.data) == SCE_OK,
            "color surface");
    require(sceGxmDepthStencilSurfaceInitDisabled(depth) == SCE_OK, "depth surface");
}
}  // namespace

GXM_TEST("a notification wait spins until the test completes the submission") {
    shim_reset();
    Session session;
    session.open();
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);
    submit_scene(session, &color, &depth, 7, true);
    require(shim_pending_fragment() == 1 && shim_pending_vertex() == 1, "both notifications are queued, not written");
    volatile unsigned int* region = sceGxmGetNotificationRegion();
    require(region[2] == 0, "the region starts at zero and the GPU has written nothing");

    SceGxmNotification wait_for{region + 2, 7};
    std::atomic<bool> done{false};
    std::atomic<int> result{-1};
    std::thread waiter([&] {
        result = sceGxmNotificationWait(&wait_for);
        done = true;
    });
    for (int i = 0; i < 2000 && shim_waiting() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    require(shim_waiting() == 1, "the waiter is inside sceGxmNotificationWait");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    require(!done, "the wait does not return before the fragment work completes");
    require(shim_complete_vertex(7) == 1, "completing the vertex serial writes the vertex notification only");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    require(!done && region[1] == 7 && region[2] == 0, "the vertex word is written; the fragment word still is not");
    require(shim_complete_fragment(7) == 1, "completing the fragment serial");
    waiter.join();
    require(done && result == SCE_OK && shim_waiting() == 0, "the wait returned success");
    require(shim_wait_calls() == 1, "one wait entered");
    session.close();
    require_clean();
}

GXM_TEST("completing a serial completes the earlier submissions too, in order") {
    shim_reset();
    Session session;
    session.open();
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);
    volatile unsigned int* region = sceGxmGetNotificationRegion();
    for (uint32_t serial = 1; serial <= 3; ++serial) {
        SceGxmNotification fragment{region + serial, serial};
        require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, nullptr, &color, &depth) == SCE_OK, "begin");
        require(sceGxmEndScene(session.context, nullptr, &fragment) == SCE_OK, "end");
    }
    require(shim_pending_fragment() == 3, "three submitted");
    require(shim_complete_fragment(99) == 0, "an unknown serial completes nothing");
    require(shim_complete_fragment(2) == 2 && region[1] == 1 && region[2] == 2 && region[3] == 0, "serial 2 completes 1 and 2");
    require(shim_complete_all() == 1 && region[3] == 3, "the rest");
    session.close();
    require_clean();
}

GXM_TEST("auto-complete lets a single-threaded test pass a wait, and a wait nobody completes times out") {
    shim_reset();
    Session session;
    session.open();
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);
    submit_scene(session, &color, &depth, 5, false);
    volatile unsigned int* region = sceGxmGetNotificationRegion();
    SceGxmNotification wait_for{region + 2, 5};
    shim_set_auto_complete_on_wait(true);
    require(sceGxmNotificationWait(&wait_for) == SCE_OK && region[2] == 5, "the wait completed the submission itself");
    shim_set_auto_complete_on_wait(false);
    SceGxmNotification never{region + 9, 1};
    shim_set_wait_timeout_ms(30);
    require(sceGxmNotificationWait(&never) == code(SCE_GXM_ERROR_DRIVER), "a stuck wait gives up");
    require(contains(shim_violations(), "timed out"), "and says so");
    SceGxmNotification outside{reinterpret_cast<volatile unsigned int*>(session.data), 1};
    require(sceGxmNotificationWait(&outside) == code(SCE_GXM_ERROR_INVALID_VALUE), "an address outside the region is refused");
    require(sceGxmNotificationWait(nullptr) == code(SCE_GXM_ERROR_INVALID_POINTER), "null is refused");
}

GXM_TEST("the display queue copies its data, runs the callback on a pump, and flags it") {
    shim_reset();
    Session session;
    session.open(2);
    SessionDisplayData data{session.data};
    for (int i = 0; i < 2; ++i) require(sceGxmDisplayQueueAddEntry(session.sync[0], session.sync[1], &data) == SCE_OK, "add entry");
    data.address = nullptr;   // the queue holds a copy
    require(shim_display_pending() == 2 && Session::display_callbacks == 0, "nothing runs until the display thread does");
    require(sceGxmDisplayQueueAddEntry(session.sync[0], session.sync[1], &data) == SCE_OK, "a third entry on a full queue");
    require(Session::display_callbacks == 1 && shim_display_pending() == 2, "a full queue retires the oldest entry first");
    require(sceGxmDisplayQueueAddEntry(nullptr, session.sync[1], &data) == code(SCE_GXM_ERROR_INVALID_POINTER), "null sync");
    require(shim_pump_display_queue(1) == 1 && Session::display_callbacks == 2, "pump one");
    const size_t set = shim_find("sceDisplaySetFrameBuf");
    require(set != SIZE_MAX && shim_calls()[set].in_display_callback, "the flip is recorded as made inside the callback");
    const GxmBlob* frame = shim_blob(shim_calls()[set], 0);
    SceDisplayFrameBuf copy;
    std::memcpy(&copy, frame->bytes.data(), sizeof(copy));
    require(copy.base == session.data, "the callback received the data copied at AddEntry, not the cleared original");
    require(shim_calls()[set].args[1] == uint64_t(SCE_DISPLAY_SETBUF_NEXTFRAME), "NEXTFRAME (spec M17-D13)");
    session.close();
    require(Session::display_callbacks == 3, "sceGxmDisplayQueueFinish ran the rest");
    require_clean();
}

namespace {
void evil_callback(const void*) {
    SceGxmNotification outside{sceGxmGetNotificationRegion(), 0};
    outside.value = 0;
    // Sony's gxm/display_queue.h: no libgxm synchronization or context function in the callback.
    sceGxmNotificationWait(&outside);
}
}  // namespace

GXM_TEST("a libgxm wait inside the display callback fails with SCE_GXM_ERROR_INVALID_THREAD") {
    shim_reset();
    SceGxmInitializeParams params{};
    params.displayQueueMaxPendingCount = 3;
    params.displayQueueCallback = &evil_callback;
    params.displayQueueCallbackDataSize = 4;
    params.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    require(sceGxmInitialize(&params) == SCE_OK, "init");
    SceGxmSyncObject* a = nullptr;
    SceGxmSyncObject* b = nullptr;
    sceGxmSyncObjectCreate(&a);
    sceGxmSyncObjectCreate(&b);
    uint32_t data = 0;
    require(sceGxmDisplayQueueAddEntry(a, b, &data) == SCE_OK, "add");
    require(shim_pump_display_queue() == 1, "pumped");
    require(contains(shim_violations(), "display queue callback"), "the violation is recorded");
    const size_t wait = shim_find("sceGxmNotificationWait");
    require(wait != SIZE_MAX && shim_calls()[wait].in_display_callback, "and the call is marked");
    require(kShimErrorInvalidThread == static_cast<int>(0x805B0018u), "Sony's value for the code");
}

// ---- a whole session ----------------------------------------------------------------------------------------------

namespace {
ShimProgramSpec vertex_spec() {
    ShimProgramSpec spec;
    spec.type = SCE_GXM_VERTEX_PROGRAM;
    spec.size_bytes = 128;
    spec.default_uniform_buffer_bytes = 64;
    ShimParameter mvp;
    mvp.name = "u_mvp";
    mvp.component_count = 4;
    mvp.array_size = 4;
    mvp.resource_index = 0;
    spec.parameters.push_back(mvp);
    ShimParameter position;
    position.name = "a_position";
    position.category = SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE;
    position.semantic = SCE_GXM_PARAMETER_SEMANTIC_POSITION;
    position.component_count = 3;
    spec.parameters.push_back(position);
    return spec;
}

ShimProgramSpec fragment_spec() {
    ShimProgramSpec spec;
    spec.type = SCE_GXM_FRAGMENT_PROGRAM;
    spec.size_bytes = 96;
    spec.default_uniform_buffer_bytes = 16;
    ShimParameter color;
    color.name = "u_color";
    color.component_count = 4;
    spec.parameters.push_back(color);
    return spec;
}

struct Programs {
    const SceGxmProgram* vertex_gxp = nullptr;
    const SceGxmProgram* fragment_gxp = nullptr;
    SceGxmShaderPatcherId vertex_id = nullptr;
    SceGxmShaderPatcherId fragment_id = nullptr;
    SceGxmVertexProgram* vertex = nullptr;
    SceGxmFragmentProgram* fragment = nullptr;
};

SceGxmVertexAttribute position_attribute() {
    SceGxmVertexAttribute attribute{};
    attribute.streamIndex = 0;
    attribute.offset = 0;
    attribute.format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    attribute.componentCount = 3;
    attribute.regIndex = 0;
    return attribute;
}

Programs make_programs(Session& session) {
    Programs programs;
    programs.vertex_gxp = shim_make_program(vertex_spec());
    programs.fragment_gxp = shim_make_program(fragment_spec());
    require(sceGxmProgramCheck(programs.vertex_gxp) == SCE_OK && sceGxmProgramCheck(programs.fragment_gxp) == SCE_OK, "check");
    require(sceGxmShaderPatcherRegisterProgram(session.patcher, programs.vertex_gxp, &programs.vertex_id) == SCE_OK, "register vertex");
    require(sceGxmShaderPatcherRegisterProgram(session.patcher, programs.fragment_gxp, &programs.fragment_id) == SCE_OK, "register fragment");
    const SceGxmVertexAttribute attribute = position_attribute();
    SceGxmVertexStream stream{12, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    require(sceGxmShaderPatcherCreateVertexProgram(session.patcher, programs.vertex_id, &attribute, 1, &stream, 1, &programs.vertex) == SCE_OK,
            "create vertex program");
    SceGxmBlendInfo blend{};
    blend.colorMask = SCE_GXM_COLOR_MASK_ALL;
    blend.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    blend.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
    blend.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    require(sceGxmShaderPatcherCreateFragmentProgram(session.patcher, programs.fragment_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                     SCE_GXM_MULTISAMPLE_NONE, &blend, programs.vertex_gxp, &programs.fragment) == SCE_OK,
            "create fragment program");
    return programs;
}

// The SDK's rule (graphics guide 4.6, 11.3): a program is released only when the GPU is done with it and it is no longer
// set on the context, so this unbinds first. The caller has retired the GPU work.
void release_programs(Session& session, Programs& programs) {
    sceGxmSetVertexProgram(session.context, nullptr);
    sceGxmSetFragmentProgram(session.context, nullptr);
    require(sceGxmShaderPatcherReleaseVertexProgram(session.patcher, programs.vertex) == SCE_OK, "release vertex");
    require(sceGxmShaderPatcherReleaseFragmentProgram(session.patcher, programs.fragment) == SCE_OK, "release fragment");
    require(sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.vertex_id) == SCE_OK, "unregister vertex");
    require(sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.fragment_id) == SCE_OK, "unregister fragment");
}
}  // namespace

GXM_TEST("a whole frame runs through the shim without a violation") {
    shim_reset();
    Session session;
    session.open();
    Programs programs = make_programs(session);
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);

    uint16_t* indices = reinterpret_cast<uint16_t*>(session.data + 0x1000);
    float* vertices = reinterpret_cast<float*>(session.data + 0x2000);
    indices[0] = 0; indices[1] = 1; indices[2] = 2;
    std::memset(vertices, 0, 36);

    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, session.sync[0], &color, &depth) == SCE_OK, "begin");
    sceGxmSetVertexProgram(session.context, programs.vertex);
    sceGxmSetFragmentProgram(session.context, programs.fragment);
    void* vertex_buffer = nullptr;
    void* fragment_buffer = nullptr;
    require(sceGxmReserveVertexDefaultUniformBuffer(session.context, &vertex_buffer) == SCE_OK && vertex_buffer, "reserve vertex");
    require(sceGxmReserveFragmentDefaultUniformBuffer(session.context, &fragment_buffer) == SCE_OK && fragment_buffer, "reserve fragment");
    const SceGxmProgramParameter* mvp = sceGxmProgramFindParameterByName(programs.vertex_gxp, "u_mvp");
    require(mvp != nullptr && sceGxmProgramParameterGetCategory(mvp) == SCE_GXM_PARAMETER_CATEGORY_UNIFORM, "find the uniform");
    float matrix[16];
    for (int i = 0; i < 16; ++i) matrix[i] = float(i);
    require(sceGxmSetUniformDataF(vertex_buffer, mvp, 0, 16, matrix) == SCE_OK, "set uniform data");
    require(std::memcmp(vertex_buffer, matrix, sizeof(matrix)) == 0, "the data reached the reserved buffer");
    require(sceGxmSetVertexStream(session.context, 0, vertices) == SCE_OK, "stream");
    sceGxmSetFrontDepthFunc(session.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, 3) == SCE_OK, "draw");
    volatile unsigned int* region = sceGxmGetNotificationRegion();
    SceGxmNotification fragment{region, 1};
    require(sceGxmEndScene(session.context, nullptr, &fragment) == SCE_OK, "end");
    require(sceGxmPadHeartbeat(&color, session.sync[0]) == SCE_OK, "pad heartbeat");
    SessionDisplayData display{session.data};
    require(sceGxmDisplayQueueAddEntry(session.sync[0], session.sync[1], &display) == SCE_OK, "present");
    require(shim_pump_display_queue() == 1, "the display thread flips");
    require(shim_complete_fragment(1) == 1, "the GPU finishes");
    require(sceGxmNotificationWait(&fragment) == SCE_OK, "and a wait passes");

    release_programs(session, programs);
    session.close();
    require_clean();
    require(shim_live(ShimObject::Context) == 0 && shim_live(ShimObject::VertexProgram) == 0 && shim_live(ShimObject::RegisteredProgram) == 0,
            "everything was destroyed");
    // The order the plan's Task 27 tests rely on: the heartbeat precedes the queue entry; no finish before teardown.
    require(shim_find("sceGxmPadHeartbeat") < shim_find("sceGxmDisplayQueueAddEntry"), "heartbeat before AddEntry");
    require(shim_find("sceGxmFinish") > shim_find("sceGxmEndScene"), "sceGxmFinish only at teardown");
}

GXM_TEST("a draw is refused outside a scene, without a program, a reserved buffer or mapped data") {
    shim_reset();
    Session session;
    session.open();
    Programs programs = make_programs(session);
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);
    uint16_t* indices = reinterpret_cast<uint16_t*>(session.data + 0x1000);
    indices[0] = indices[1] = indices[2] = 0;

    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, 3) == code(SCE_GXM_ERROR_NOT_WITHIN_SCENE),
            "outside a scene");
    require(sceGxmEndScene(session.context, nullptr, nullptr) == code(SCE_GXM_ERROR_NOT_WITHIN_SCENE), "end without begin");
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, nullptr, nullptr, nullptr) == code(SCE_GXM_ERROR_INVALID_VALUE),
            "a scene with neither surface");
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, session.sync[0], nullptr, &color, &depth) == code(SCE_GXM_ERROR_INVALID_POINTER),
            "the reserved vertex sync object must be NULL");
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, nullptr, &color, &depth) == SCE_OK, "begin");
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, nullptr, &color, &depth) == code(SCE_GXM_ERROR_WITHIN_SCENE),
            "nested scene");
    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, 3) == code(SCE_GXM_ERROR_NULL_PROGRAM),
            "no program set");
    sceGxmSetVertexProgram(session.context, programs.vertex);
    sceGxmSetFragmentProgram(session.context, programs.fragment);
    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, 3) == code(SCE_GXM_ERROR_UNIFORM_BUFFER_NOT_RESERVED),
            "a required default uniform buffer was not reserved");
    void* vertex_buffer = nullptr;
    void* fragment_buffer = nullptr;
    sceGxmReserveVertexDefaultUniformBuffer(session.context, &vertex_buffer);
    sceGxmReserveFragmentDefaultUniformBuffer(session.context, &fragment_buffer);
    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, 3) == code(kShimErrorInvalidMapping),
            "an unset vertex stream (not in mapped memory)");
    sceGxmSetVertexStream(session.context, 0, session.data + 0x2000);
    uint16_t host_indices[3] = {0, 1, 2};
    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, host_indices, 3) == code(kShimErrorInvalidMapping),
            "indices in ordinary host memory are not GPU-readable");
    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, 3) == SCE_OK, "a valid draw");
    static_cast<uint8_t*>(fragment_buffer)[16] = 0;   // one byte past the 16-byte buffer
    require(sceGxmDraw(session.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, 3) == kShimErrorBufferOverrun,
            "a write past a default uniform buffer is caught at the next draw");
    static_cast<uint8_t*>(fragment_buffer)[16] = 0xA5;
    sceGxmSetFragmentProgram(session.context, programs.fragment);
    require(sceGxmEndScene(session.context, nullptr, nullptr) == SCE_OK, "end");
    release_programs(session, programs);
    session.close();
}

GXM_TEST("a program released while still set on the context is a violation") {
    shim_reset();
    Session session;
    session.open();
    Programs programs = make_programs(session);
    sceGxmSetVertexProgram(session.context, programs.vertex);
    sceGxmSetFragmentProgram(session.context, programs.fragment);
    require(sceGxmShaderPatcherReleaseVertexProgram(session.patcher, programs.vertex) == SCE_OK, "the release itself goes through");
    require(contains(shim_violations(), "sceGxmShaderPatcherReleaseVertexProgram: still set on a context"), "the vertex program was bound");
    require(sceGxmShaderPatcherReleaseFragmentProgram(session.patcher, programs.fragment) == SCE_OK, "release fragment");
    require(contains(shim_violations(), "sceGxmShaderPatcherReleaseFragmentProgram: still set on a context"), "the fragment program was bound");
    require(sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.vertex_id) == SCE_OK &&
                sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.fragment_id) == SCE_OK,
            "unregister");
    session.close();
}

GXM_TEST("a program released while the GPU may still run work that uses it is a violation") {
    shim_reset();
    Session session;
    session.open();
    Programs programs = make_programs(session);
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, session.sync[0], &color, &depth) == SCE_OK, "begin");
    volatile unsigned int* region = sceGxmGetNotificationRegion();
    SceGxmNotification fragment{region, 1};
    require(sceGxmEndScene(session.context, nullptr, &fragment) == SCE_OK, "end: the fragment work is in flight");
    sceGxmSetVertexProgram(session.context, nullptr);
    sceGxmSetFragmentProgram(session.context, nullptr);

    require(sceGxmShaderPatcherReleaseVertexProgram(session.patcher, programs.vertex) == SCE_OK, "release vertex");
    require(contains(shim_violations(), "sceGxmShaderPatcherReleaseVertexProgram: the GPU still has 0 vertex and 1 fragment notification(s) pending"),
            "a release with work in flight: " + describe(shim_violations()));
    require(sceGxmShaderPatcherReleaseFragmentProgram(session.patcher, programs.fragment) == SCE_OK, "release fragment");
    require(sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.vertex_id) == SCE_OK, "unregister vertex");
    require(contains(shim_violations(), "sceGxmShaderPatcherUnregisterProgram: the GPU still has 0 vertex and 1 fragment notification(s) pending"),
            "an unregister with work in flight");

    sceGxmFinish(session.context);   // keep the session's teardown tidy
    session.close();
}

GXM_TEST("after sceGxmFinish and an unbind, releasing and unregistering the programs is clean") {
    shim_reset();
    Session session;
    session.open();
    Programs programs = make_programs(session);
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, session.sync[0], &color, &depth) == SCE_OK, "begin");
    sceGxmSetVertexProgram(session.context, programs.vertex);
    sceGxmSetFragmentProgram(session.context, programs.fragment);
    SceGxmNotification fragment{sceGxmGetNotificationRegion(), 1};
    require(sceGxmEndScene(session.context, nullptr, &fragment) == SCE_OK, "end");
    sceGxmFinish(session.context);
    release_programs(session, programs);   // unbinds, then releases and unregisters
    session.close();
    require_clean();
}

GXM_TEST("a context used by two threads is a violation") {
    shim_reset();
    Session session;
    session.open();
    sceGxmSetFrontDepthFunc(session.context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    require_clean();
    std::thread other([&] { sceGxmSetBackDepthFunc(session.context, SCE_GXM_DEPTH_FUNC_ALWAYS); });
    other.join();
    require(contains(shim_violations(), "context used by thread 2 after thread 1"), "the second thread is named");
    require(shim_calls().back().thread == 2, "thread tags count threads in the order they first call");
}

GXM_TEST("finish inside a scene, and terminate with live objects, are caught") {
    shim_reset();
    Session session;
    session.open();
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    make_surfaces(session, &color, &depth);
    require(sceGxmBeginScene(session.context, 0, session.target, nullptr, nullptr, nullptr, &color, &depth) == SCE_OK, "begin");
    sceGxmFinish(session.context);
    require(contains(shim_violations(), "sceGxmFinish: called inside a scene"), "finish inside a scene");
    require(sceGxmEndScene(session.context, nullptr, nullptr) == SCE_OK, "end");
    require(sceGxmTerminate() == SCE_OK, "terminate is allowed to run");
    const std::vector<std::string> violations = shim_violations();
    require(contains(violations, "context(s) not destroyed") && contains(violations, "render target(s) not destroyed") &&
                contains(violations, "shader patcher was not destroyed") && contains(violations, "still mapped"),
            "and reports what was left:" + describe(violations));
}

// ---- memory and mapping -------------------------------------------------------------------------------------------

GXM_TEST("memblocks follow the Vita's granularities, budgets and mapping rules") {
    shim_reset();
    const SceKernelMemBlockType cdram = SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
    const SceKernelMemBlockType contiguous = SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW;
    require(sceKernelAllocMemBlock("odd", cdram, 4096, nullptr) == code(SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_SIZE),
            "CDRAM comes in 256 KiB units");
    require(sceKernelAllocMemBlock("odd", contiguous, 512 * 1024, nullptr) == code(SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_SIZE),
            "contiguous memory in 1 MiB units");
    require(sceKernelAllocMemBlock("odd", 0x12345678, 4096, nullptr) == code(SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_TYPE), "an unknown type");
    require(shim_violations().size() == 3, "each refusal is also a violation");
    shim_reset();

    shim_set_memory_budget(ShimMemory::PhysicallyContiguous, 2 * 1024 * 1024);
    const SceUID a = sceKernelAllocMemBlock("a", contiguous, 1024 * 1024, nullptr);
    const SceUID b = sceKernelAllocMemBlock("b", contiguous, 1024 * 1024, nullptr);
    require(a >= 0 && b >= 0, "two blocks fit");
    require(sceKernelAllocMemBlock("c", contiguous, 1024 * 1024, nullptr) == code(SCE_KERNEL_ERROR_NO_MEMORY), "the third does not");
    SceKernelFreeMemorySizeInfo info{};
    info.size = int(sizeof(info));
    require(sceKernelGetFreeMemorySize(&info) == SCE_OK && info.size_phycont == 0 && info.size_cdram == 112 * 1024 * 1024,
            "free sizes follow the budgets");
    void* base_a = nullptr;
    void* base_b = nullptr;
    sceKernelGetMemBlockBase(a, &base_a);
    sceKernelGetMemBlockBase(b, &base_b);
    require(reinterpret_cast<uintptr_t>(base_a) % (1024 * 1024) == 0 && base_a != base_b, "blocks are aligned to their granularity");
    require(sceKernelGetMemBlockBase(12345, &base_a) == code(SCE_KERNEL_ERROR_INVALID_UID), "unknown uid");
    require(sceKernelFreeMemBlock(a) == SCE_OK && sceKernelFreeMemBlock(a) == code(SCE_KERNEL_ERROR_INVALID_UID), "free once");
    require(shim_memory_in_use(ShimMemory::PhysicallyContiguous) == 1024 * 1024, "accounting");
    require(static_cast<uint8_t*>(base_b)[100] == 0xCD, "new memory holds the fill pattern, not zeros");
    require(shim_memblock_of(static_cast<uint8_t*>(base_b) + 5) == b && shim_memblock_of(&info) == -1, "which block an address is in");
}

GXM_TEST("sceGxmMapMemory needs initialization, alignment, a memblock and a range mapped once") {
    shim_reset();
    const SceUID uid = sceKernelAllocMemBlock("pool", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 256 * 1024, nullptr);
    void* base = nullptr;
    sceKernelGetMemBlockBase(uid, &base);
    require(sceGxmMapMemory(base, 256 * 1024, SCE_GXM_MEMORY_ATTRIB_RW) == code(SCE_GXM_ERROR_UNINITIALIZED), "before init");

    SceGxmInitializeParams params{};
    params.displayQueueMaxPendingCount = 3;
    params.displayQueueCallback = &Session::display_callback;
    params.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    require(sceGxmInitialize(&params) == SCE_OK, "init");
    require(sceGxmMapMemory(static_cast<uint8_t*>(base) + 16, 4096, SCE_GXM_MEMORY_ATTRIB_RW) == code(SCE_GXM_ERROR_INVALID_POINTER), "unaligned base");
    require(sceGxmMapMemory(base, 100, SCE_GXM_MEMORY_ATTRIB_RW) == code(SCE_GXM_ERROR_INVALID_VALUE), "unaligned size");
    require(sceGxmMapMemory(base, 256 * 1024, SCE_GXM_MEMORY_ATTRIB_RW) == SCE_OK, "map");
    require(sceGxmMapMemory(static_cast<uint8_t*>(base) + 4096, 4096, SCE_GXM_MEMORY_ATTRIB_READ) == code(SCE_GXM_ERROR_DRIVER), "mapped twice");
    require(contains(shim_violations(), "overlaps one already mapped"), "and recorded");
    std::vector<uint8_t> host(8192);
    require(sceGxmMapMemory(host.data(), 4096, SCE_GXM_MEMORY_ATTRIB_RW) == code(SCE_GXM_ERROR_INVALID_POINTER), "memory that is no memblock");
    require(shim_mappings().size() == 1 && std::string(shim_mappings()[0].kind) == "gpu" && shim_memblock_is_mapped(uid), "one mapping");
    require(sceKernelFreeMemBlock(uid) == SCE_OK && contains(shim_violations(), "still mapped"), "freeing a mapped block is caught");
    require(sceGxmUnmapMemory(base) == SCE_OK && sceGxmUnmapMemory(base) == code(SCE_GXM_ERROR_INVALID_POINTER), "unmap once");
}

GXM_TEST("user memory may be mapped for the GPU only when it is uncached (spec M17-D5a)") {
    // The frame arenas are USER_RW_UNCACHE memblocks: the GPU reads them as fast as contiguous memory. Cached user memory
    // (USER_RW, the newlib heap's kind) the GPU reads through the CPU's snooped port, 5.5 times slower (spikes note S6):
    // mapping it is a mistake the shim reports.
    shim_reset();
    Session session;
    session.open();
    const SceUID uncached = sceKernelAllocMemBlock("arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, 64 * 1024, nullptr);
    const SceUID cached = sceKernelAllocMemBlock("heap", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, 64 * 1024, nullptr);
    void* uncached_base = nullptr;
    void* cached_base = nullptr;
    require(uncached >= 0 && cached >= 0 && sceKernelGetMemBlockBase(uncached, &uncached_base) == SCE_OK &&
                sceKernelGetMemBlockBase(cached, &cached_base) == SCE_OK,
            "two user blocks");
    require(sceGxmMapMemory(uncached_base, 64 * 1024, SCE_GXM_MEMORY_ATTRIB_READ) == SCE_OK, "uncached maps");
    require(shim_violations().empty(), "without a violation: " + describe(shim_violations()));
    sceGxmMapMemory(cached_base, 64 * 1024, SCE_GXM_MEMORY_ATTRIB_READ);
    require(contains(shim_violations(), "cached user memory"), "cached user memory is reported: " + describe(shim_violations()));
    sceGxmUnmapMemory(uncached_base);
    sceGxmUnmapMemory(cached_base);
    sceKernelFreeMemBlock(uncached);
    sceKernelFreeMemBlock(cached);
    session.close();
}

GXM_TEST("sysmodules load and unload in the order the core asks") {
    shim_reset();
    require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == code(SCE_SYSMODULE_ERROR_UNLOADED), "not loaded");
    require(sceSysmoduleLoadModule(SCE_SYSMODULE_RAZOR_HUD) == SCE_OK && sceSysmoduleLoadModule(SCE_SYSMODULE_RAZOR_CAPTURE) == SCE_OK, "load");
    require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == SCE_SYSMODULE_LOADED, "loaded");
    require(sceSysmoduleUnloadModule(SCE_SYSMODULE_RAZOR_HUD) == SCE_OK &&
                sceSysmoduleUnloadModule(SCE_SYSMODULE_RAZOR_HUD) == code(SCE_SYSMODULE_ERROR_UNLOADED),
            "unload once");
    require(shim_find("sceSysmoduleLoadModule") < shim_find("sceSysmoduleUnloadModule"), "recorded in order");
}

// ---- the shader patcher -------------------------------------------------------------------------------------------

GXM_TEST("the shader patcher finds or creates programs with reference counts and runs its allocation callbacks") {
    shim_reset();
    Session session;
    session.open();
    Programs programs = make_programs(session);
    require(sceGxmShaderPatcherGetHostMemAllocated(session.patcher) > 0 && sceGxmShaderPatcherGetVertexUsseMemAllocated(session.patcher) == 256 &&
                sceGxmShaderPatcherGetFragmentUsseMemAllocated(session.patcher) == 512,
            "the shim asked the callbacks for host and USSE memory");
    const SceGxmVertexAttribute attribute = position_attribute();
    SceGxmVertexStream stream{12, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    SceGxmVertexProgram* again = nullptr;
    require(sceGxmShaderPatcherCreateVertexProgram(session.patcher, programs.vertex_id, &attribute, 1, &stream, 1, &again) == SCE_OK &&
                again == programs.vertex,
            "the same description finds the same program");
    unsigned count = 0;
    require(sceGxmShaderPatcherGetVertexProgramRefCount(session.patcher, programs.vertex, &count) == SCE_OK && count == 2, "now two references");
    SceGxmVertexAttribute other = attribute;
    other.componentCount = 4;
    SceGxmVertexProgram* different = nullptr;
    require(sceGxmShaderPatcherCreateVertexProgram(session.patcher, programs.vertex_id, &other, 1, &stream, 1, &different) == SCE_OK &&
                different != programs.vertex && shim_live(ShimObject::VertexProgram) == 2,
            "another description is another program");
    require(sceGxmShaderPatcherReleaseVertexProgram(session.patcher, different) == SCE_OK && shim_live(ShimObject::VertexProgram) == 1,
            "a count of zero destroys it");
    require(sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.vertex_id) == code(SCE_GXM_ERROR_PROGRAM_IN_USE), "still in use");
    require(sceGxmShaderPatcherDestroy(session.patcher) == code(SCE_GXM_ERROR_PROGRAM_IN_USE), "destroying the patcher with programs alive");
    require(sceGxmShaderPatcherReleaseVertexProgram(session.patcher, programs.vertex) == SCE_OK &&
                sceGxmShaderPatcherReleaseVertexProgram(session.patcher, programs.vertex) == SCE_OK &&
                sceGxmShaderPatcherReleaseVertexProgram(session.patcher, programs.vertex) == code(SCE_GXM_ERROR_INVALID_VALUE),
            "two releases, and a third on a destroyed program");
    programs.vertex = nullptr;
    require(sceGxmShaderPatcherReleaseFragmentProgram(session.patcher, programs.fragment) == SCE_OK, "release fragment");
    require(sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.vertex_id) == SCE_OK &&
                sceGxmShaderPatcherUnregisterProgram(session.patcher, programs.fragment_id) == SCE_OK,
            "unregister");
    require(sceGxmShaderPatcherGetVertexUsseMemAllocated(session.patcher) == 0, "and the USSE memory was returned");
    session.close();
    require_clean();
}

GXM_TEST("a failed allocation in the patcher fails the create, leaves nothing behind and names the pool") {
    shim_reset();
    Session session;
    session.open();
    const SceGxmProgram* gxp = shim_make_program(vertex_spec());
    SceGxmShaderPatcherId id = nullptr;
    require(sceGxmShaderPatcherRegisterProgram(session.patcher, gxp, &id) == SCE_OK, "register");
    const SceGxmVertexAttribute attribute = position_attribute();
    SceGxmVertexStream stream{12, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    session.usse_cursor[0] = 256 * 1024;   // the vertex USSE heap is full
    const unsigned host_before = sceGxmShaderPatcherGetHostMemAllocated(session.patcher);
    SceGxmVertexProgram* program = nullptr;
    require(sceGxmShaderPatcherCreateVertexProgram(session.patcher, id, &attribute, 1, &stream, 1, &program) == kShimErrorOutOfVertexUsseMemory,
            "the vertex USSE pool is named by the code");
    require(shim_live(ShimObject::VertexProgram) == 0 && sceGxmShaderPatcherGetHostMemAllocated(session.patcher) == host_before &&
                sceGxmShaderPatcherGetVertexUsseMemAllocated(session.patcher) == 0,
            "no program, and the host memory the create took first was given back");
    shim_fail("sceGxmShaderPatcherCreateVertexProgram", code(SCE_GXM_ERROR_OUT_OF_MEMORY));
    require(sceGxmShaderPatcherCreateVertexProgram(session.patcher, id, &attribute, 1, &stream, 1, &program) == code(SCE_GXM_ERROR_OUT_OF_MEMORY),
            "an injected failure");
    require(sceGxmShaderPatcherUnregisterProgram(session.patcher, id) == SCE_OK, "unregister");
    session.close();
}

GXM_TEST("blending a format the patcher cannot blend is unsupported") {
    shim_reset();
    Session session;
    session.open();
    const SceGxmProgram* gxp = shim_make_program(fragment_spec());
    SceGxmShaderPatcherId id = nullptr;
    sceGxmShaderPatcherRegisterProgram(session.patcher, gxp, &id);
    SceGxmBlendInfo blend{};
    blend.colorMask = SCE_GXM_COLOR_MASK_ALL;
    blend.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    SceGxmFragmentProgram* program = nullptr;
    require(sceGxmShaderPatcherCreateFragmentProgram(session.patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_USHORT2, SCE_GXM_MULTISAMPLE_NONE,
                                                     &blend, nullptr, &program) == code(SCE_GXM_ERROR_UNSUPPORTED),
            "Sony's gxm/shader_patcher.h");
    require(sceGxmShaderPatcherCreateFragmentProgram(session.patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_USHORT2, SCE_GXM_MULTISAMPLE_NONE,
                                                     nullptr, nullptr, &program) == SCE_OK,
            "without blending it is fine");
    sceGxmShaderPatcherReleaseFragmentProgram(session.patcher, program);
    sceGxmShaderPatcherUnregisterProgram(session.patcher, id);
    session.close();
}

GXM_TEST("sceGxmProgramCheck needs the magic and 16-byte alignment, and works before sceGxmInitialize") {
    shim_reset();
    const SceGxmProgram* good = shim_make_plain_program(64);
    require(sceGxmProgramCheck(good) == SCE_OK, "a program, with libgxm not initialized (spec M17-D10)");
    require(sceGxmProgramCheck(nullptr) == code(SCE_GXM_ERROR_INVALID_POINTER), "null");
    require(sceGxmProgramCheck(reinterpret_cast<const SceGxmProgram*>(reinterpret_cast<const uint8_t*>(good) + 4)) ==
                code(SCE_GXM_ERROR_INVALID_ALIGNMENT),
            "misaligned");
    alignas(16) static const uint8_t junk[32] = {1, 2, 3, 4};
    require(sceGxmProgramCheck(reinterpret_cast<const SceGxmProgram*>(junk)) == code(SCE_GXM_ERROR_INVALID_VALUE), "no magic");
    require(sceGxmProgramGetSize(good) == 64 && sceGxmProgramGetType(good) == SCE_GXM_VERTEX_PROGRAM, "the model answers");
}

// ---- textures and surfaces ----------------------------------------------------------------------------------------

GXM_TEST("textures keep their state in the SDK's control word fields") {
    shim_reset();
    alignas(16) static uint8_t pixels[64];
    SceGxmTexture texture;
    require(sceGxmTextureInitSwizzled(&texture, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 64, 32, 3) == SCE_OK, "init swizzled");
    require(sceGxmTextureGetType(&texture) == SCE_GXM_TEXTURE_SWIZZLED && sceGxmTextureGetWidth(&texture) == 64 &&
                sceGxmTextureGetHeight(&texture) == 32 && sceGxmTextureGetMipmapCount(&texture) == 3 &&
                sceGxmTextureGetFormat(&texture) == SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR && sceGxmTextureGetData(&texture) == pixels,
            "round trip");
    SceGxmTexture copy = texture;
    require(sceGxmTextureGetData(&copy) == pixels && sceGxmTextureGetWidth(&copy) == 64, "a copy keeps its meaning");
    require(sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_LINEAR) == SCE_OK &&
                sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT) == SCE_OK &&
                sceGxmTextureSetMipFilter(&texture, SCE_GXM_TEXTURE_MIP_FILTER_ENABLED) == SCE_OK &&
                sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_MIRROR) == SCE_OK &&
                sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP) == SCE_OK,
            "setters");
    require(sceGxmTextureGetMinFilter(&texture) == SCE_GXM_TEXTURE_FILTER_LINEAR && sceGxmTextureGetMagFilter(&texture) == SCE_GXM_TEXTURE_FILTER_POINT &&
                sceGxmTextureGetMipFilter(&texture) == SCE_GXM_TEXTURE_MIP_FILTER_ENABLED &&
                sceGxmTextureGetUAddrMode(&texture) == SCE_GXM_TEXTURE_ADDR_MIRROR && sceGxmTextureGetVAddrMode(&texture) == SCE_GXM_TEXTURE_ADDR_CLAMP,
            "getters");
    require(sceGxmTextureSetWidth(&texture, 48) == code(SCE_GXM_ERROR_INVALID_ALIGNMENT), "a swizzled width must be a power of two");
    require(sceGxmTextureInitSwizzled(&texture, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 48, 32, 0) == code(SCE_GXM_ERROR_INVALID_VALUE),
            "and so must the size at init");
    require(sceGxmTextureInitLinear(&texture, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 640, 480, 0) == SCE_OK &&
                sceGxmTextureGetWidth(&texture) == 640 && sceGxmTextureGetHeight(&texture) == 480 && sceGxmTextureGetMipmapCount(&texture) == 1,
            "a linear texture takes any size");
    require(sceGxmTextureInitLinear(&texture, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 4097, 8, 0) == code(SCE_GXM_ERROR_INVALID_VALUE), "over 4096");
    require(sceGxmTextureInitLinear(&texture, pixels + 1, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 8, 8, 0) == code(SCE_GXM_ERROR_INVALID_ALIGNMENT), "unaligned data");
    require(sceGxmTextureInitLinearStrided(&texture, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 10, 4, 100) == SCE_OK &&
                sceGxmTextureGetStride(&texture) == 100 && sceGxmTextureGetType(&texture) == SCE_GXM_TEXTURE_LINEAR_STRIDED,
            "strided");
    require(sceGxmTextureValidate(&texture) == SCE_OK, "valid");
    sceGxmTextureSetData(&texture, nullptr);
    require(sceGxmTextureValidate(&texture) == code(SCE_GXM_ERROR_INVALID_TEXTURE_DATA_POINTER), "a null data pointer is invalid at use");
}

GXM_TEST("surfaces keep their state across a copy") {
    shim_reset();
    Session session;
    session.open();
    SceGxmColorSurface surface;
    require(sceGxmColorSurfaceInit(&surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                   SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, 960, session.data) == SCE_OK,
            "init");
    SceGxmColorSurface copy = surface;
    unsigned x_min = 9, y_min = 9, x_max = 0, y_max = 0;
    sceGxmColorSurfaceGetClip(&copy, &x_min, &y_min, &x_max, &y_max);
    require(sceGxmColorSurfaceIsEnabled(&copy) && sceGxmColorSurfaceGetData(&copy) == session.data &&
                sceGxmColorSurfaceGetStrideInPixels(&copy) == 960 && x_min == 0 && y_min == 0 && x_max == 959 && y_max == 543,
            "enabled, data, stride and the default full clip");
    sceGxmColorSurfaceSetClip(&copy, 117, 0, 841, 543);
    sceGxmColorSurfaceGetClip(&copy, &x_min, &y_min, &x_max, &y_max);
    require(x_min == 117 && x_max == 841, "the 725-wide rectangle of spec M17-D13");
    require(sceGxmColorSurfaceInit(&surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                   SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, 961, session.data) == code(SCE_GXM_ERROR_INVALID_VALUE),
            "the stride is aligned to 2 pixels");

    SceGxmDepthStencilSurface depth;
    require(sceGxmDepthStencilSurfaceInit(&depth, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8, SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, 640,
                                          session.data, session.data + 0x400) == SCE_OK,
            "depth init");
    sceGxmDepthStencilSurfaceSetForceLoadMode(&depth, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&depth, 0x80);
    SceGxmDepthStencilSurface depth_copy = depth;
    require(sceGxmDepthStencilSurfaceIsEnabled(&depth_copy) && sceGxmDepthStencilSurfaceGetForceLoadMode(&depth_copy) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED &&
                sceGxmDepthStencilSurfaceGetForceStoreMode(&depth_copy) == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED &&
                sceGxmDepthStencilSurfaceGetBackgroundStencil(&depth_copy) == 0x80 && sceGxmDepthStencilSurfaceGetStrideInSamples(&depth_copy) == 640 &&
                sceGxmDepthStencilSurfaceGetFormat(&depth_copy) == SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,
            "depth state survives a copy");
    require(sceGxmDepthStencilSurfaceInit(&depth, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8, SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, 100,
                                          session.data, nullptr) == code(SCE_GXM_ERROR_INVALID_VALUE),
            "the stride is a multiple of the tile size");
    sceGxmFinish(session.context);
    sceGxmDisplayQueueFinish();
}

// ---- render targets -----------------------------------------------------------------------------------------------

GXM_TEST("render targets need a big enough, unmapped driver block and at most 8 scenes") {
    shim_reset();
    Session session;
    session.open();
    SceGxmRenderTargetParams params{};
    params.width = 640;
    params.height = 480;
    params.scenesPerFrame = 9;
    params.driverMemBlock = -1;
    unsigned bytes = 0;
    require(sceGxmGetRenderTargetMemSize(&params, &bytes) == code(SCE_GXM_ERROR_INVALID_VALUE), "9 scenes (SCE_GXM_MAX_SCENES_PER_RENDERTARGET is 8)");
    params.scenesPerFrame = 8;
    require(sceGxmGetRenderTargetMemSize(&params, &bytes) == SCE_OK && bytes > 0 && bytes % 4096 == 0, "8 scenes");
    SceUID block = -1;
    Session::alloc_and_base("driver 2", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, 1024 * 1024, &block);
    params.driverMemBlock = block;
    SceGxmRenderTarget* target = nullptr;
    require(sceGxmCreateRenderTarget(&params, &target) == SCE_OK, "create");
    SceUID reported = -1;
    require(sceGxmRenderTargetGetDriverMemBlock(target, &reported) == SCE_OK && reported == block, "one memblock per target");
    require(!shim_memblock_is_mapped(block), "driver memory stays unmapped");
    SceGxmRenderTarget* second = nullptr;
    params.driverMemBlock = 0x7777;
    require(sceGxmCreateRenderTarget(&params, &second) == code(SCE_GXM_ERROR_INVALID_VALUE), "an unknown memblock");
    require(sceGxmDestroyRenderTarget(target) == SCE_OK && sceKernelFreeMemBlock(block) == SCE_OK, "destroy, then free");
    session.close();
    require_clean();
}

int main() {
    int failed = 0;
    for (const GxmTestCase& test : gxm_test_registry()) {
        try {
            test.run();
            std::printf("PASS  %s\n", test.name);
        } catch (const std::exception& error) {
            std::printf("FAIL  %s\n      %s\n", test.name, error.what());
            ++failed;
        }
    }
    std::printf("%zu tests, %d failed\n", gxm_test_registry().size(), failed);
    return failed == 0 ? 0 : 1;
}
