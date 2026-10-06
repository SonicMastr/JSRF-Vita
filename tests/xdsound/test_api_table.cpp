// One table-driven check of the xdsound replacements that the behaviour tests (test_cursor, test_dsound) do not
// call: the reference counts, the listener and source settings, the two do-nothing functions and
// the two stored values (SetVolume, SetHeadroom). Each row is called on a real object, which must succeed, and on a
// pointer xdsound did not create, which must be refused (DSERR_INVALIDCALL) instead of dereferenced.
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include <functional>
#include <string>
#include <vector>

#include "../xkrnl/kernel_fixture.h"
#include "buffer.h"
#include "spatial.h"

using namespace xdsound;

namespace {

struct Row {
    const char* name;
    std::function<HRESULT(void*)> call;   // takes the DirectSound object or the buffer, as the row's group says
};

// IDirectSound: the deferred-settings commit and the eight listener setters (spec M6-D6).
// Well-formed SetAllParameters structures (spec M6-D6: the sizes the game passes) with DirectSound's defaults.
const xdsound::detail::Ds3dListener kListener{0x40, {}, {}, {0, 0, 1}, {0, 1, 0}, 1.0f, 1.0f, 1.0f};
const xdsound::detail::Ds3dBuffer kSource{0x4C, {}, {}, 360, 360, {0, 0, 1}, 0, 1.0f, 1e9f, 0, 1.0f, 1.0f, 1.0f};

std::vector<Row> listener_rows() {
    return {
        {"IDirectSound_CommitDeferredSettings", [](void* p) { return IDirectSound_CommitDeferredSettings(p); }},
        {"IDirectSound_SetAllParameters", [](void* p) { return IDirectSound_SetAllParameters(p, &kListener, 0); }},
        {"IDirectSound_SetDistanceFactor", [](void* p) { return IDirectSound_SetDistanceFactor(p, 1.0f, 0); }},
        {"IDirectSound_SetDopplerFactor", [](void* p) { return IDirectSound_SetDopplerFactor(p, 1.0f, 0); }},
        {"IDirectSound_SetOrientation",
         [](void* p) { return IDirectSound_SetOrientation(p, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0); }},
        {"IDirectSound_SetPosition", [](void* p) { return IDirectSound_SetPosition(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSound_SetRolloffFactor", [](void* p) { return IDirectSound_SetRolloffFactor(p, 1.0f, 0); }},
        {"IDirectSound_SetVelocity", [](void* p) { return IDirectSound_SetVelocity(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSound_SetI3DL2Listener", [](void* p) { return IDirectSound_SetI3DL2Listener(p, nullptr, 0); }},
    };
}

// IDirectSoundBuffer: the effect, mix and 3D source settings. SetVolume and SetHeadroom have their own test below
// because they store their value.
std::vector<Row> buffer_rows() {
    return {
        {"IDirectSoundBuffer_SetLFO", [](void* p) { return IDirectSoundBuffer_SetLFO(p, nullptr); }},
        {"IDirectSoundBuffer_SetEG", [](void* p) { return IDirectSoundBuffer_SetEG(p, nullptr); }},
        {"IDirectSoundBuffer_SetFilter", [](void* p) { return IDirectSoundBuffer_SetFilter(p, nullptr); }},
        {"IDirectSoundBuffer_SetMixBins", [](void* p) { return IDirectSoundBuffer_SetMixBins(p, nullptr); }},
        {"IDirectSoundBuffer_SetAllParameters",
         [](void* p) { return IDirectSoundBuffer_SetAllParameters(p, &kSource, 0); }},
        {"IDirectSoundBuffer_SetConeAngles", [](void* p) { return IDirectSoundBuffer_SetConeAngles(p, 90, 180, 0); }},
        {"IDirectSoundBuffer_SetConeOrientation",
         [](void* p) { return IDirectSoundBuffer_SetConeOrientation(p, 0.0f, 0.0f, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetConeOutsideVolume",
         [](void* p) { return IDirectSoundBuffer_SetConeOutsideVolume(p, -600, 0); }},
        {"IDirectSoundBuffer_SetMaxDistance", [](void* p) { return IDirectSoundBuffer_SetMaxDistance(p, 100.0f, 0); }},
        {"IDirectSoundBuffer_SetMinDistance", [](void* p) { return IDirectSoundBuffer_SetMinDistance(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetMode", [](void* p) { return IDirectSoundBuffer_SetMode(p, 1, 0); }},
        {"IDirectSoundBuffer_SetPosition",
         [](void* p) { return IDirectSoundBuffer_SetPosition(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSoundBuffer_SetVelocity",
         [](void* p) { return IDirectSoundBuffer_SetVelocity(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSoundBuffer_SetDistanceFactor",
         [](void* p) { return IDirectSoundBuffer_SetDistanceFactor(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetDopplerFactor", [](void* p) { return IDirectSoundBuffer_SetDopplerFactor(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetRolloffFactor", [](void* p) { return IDirectSoundBuffer_SetRolloffFactor(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetI3DL2Source", [](void* p) { return IDirectSoundBuffer_SetI3DL2Source(p, nullptr, 0); }},
    };
}

void* create_buffer(void* ds) {
    WAVEFORMATEX wfx{1, 2, 44100, 44100 * 4, 4, 16, 0};
    DSBUFFERDESC desc{0x18, 0, 0x1000, &wfx, nullptr, 0};
    void* buffer = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(ds, &desc, &buffer, nullptr) == kDS_OK);
    return buffer;
}

}  // namespace

TEST_CASE("every listener setting of IDirectSound succeeds on a real object and is refused on a foreign pointer") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    uint32_t foreign[16] = {};   // not an xdsound object: its magic is 0
    for (const Row& row : listener_rows()) {
        INFO(row.name);
        CHECK(row.call(ds) == kDS_OK);
        CHECK(row.call(foreign) == kDSErrInvalidCall);
    }
    IDirectSound_Release(ds);
}

TEST_CASE("SetAllParameters refuses a missing structure and, like the original, reads any other without checking its size") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    void* buffer = create_buffer(ds);
    CHECK(IDirectSound_SetAllParameters(ds, nullptr, 0) == kDSErrInvalidCall);
    xdsound::detail::Ds3dListener small_listener = kListener;
    small_listener.dwSize = 0x24;   // DirectSound 8's PC listener is smaller
    CHECK(IDirectSound_SetAllParameters(ds, &small_listener, 0) == kDS_OK);   // 0x001A016E does not check dwSize
    CHECK(IDirectSoundBuffer_SetAllParameters(buffer, nullptr, 0) == kDSErrInvalidCall);
    xdsound::detail::Ds3dBuffer small_source = kSource;
    small_source.dwSize = 0x40;
    CHECK(IDirectSoundBuffer_SetAllParameters(buffer, &small_source, 0) == kDS_OK);   // nor does 0x0019F48B
    IDirectSoundBuffer_Release(buffer);
    IDirectSound_Release(ds);
}

TEST_CASE("every effect and 3D setting of IDirectSoundBuffer succeeds on a real buffer and is refused on a foreign pointer") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    void* buffer = create_buffer(ds);
    uint32_t foreign[16] = {};
    for (const Row& row : buffer_rows()) {
        INFO(row.name);
        CHECK(row.call(buffer) == kDS_OK);
        CHECK(row.call(foreign) == kDSErrInvalidCall);
    }
    // A listener setting on a buffer pointer, and a buffer setting on the DirectSound object, are foreign too.
    CHECK(IDirectSound_SetDistanceFactor(buffer, 1.0f, 0) == kDSErrInvalidCall);
    CHECK(IDirectSoundBuffer_SetMode(ds, 1, 0) == kDSErrInvalidCall);
    IDirectSoundBuffer_Release(buffer);
    IDirectSound_Release(ds);
}

TEST_CASE("SetVolume and SetHeadroom store their values, and refuse a foreign pointer") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    void* buffer = create_buffer(ds);
    const detail::Buffer* state = detail::as_buffer(buffer);
    REQUIRE(state != nullptr);
    CHECK(IDirectSoundBuffer_SetVolume(buffer, -600) == kDS_OK);   // hundredths of a decibel
    CHECK(state->volume == -600);
    CHECK(IDirectSoundBuffer_SetVolume(buffer, 0) == kDS_OK);
    CHECK(state->volume == 0);
    CHECK(IDirectSoundBuffer_SetHeadroom(buffer, 3) == kDS_OK);
    CHECK(state->headroom == 3);
    uint32_t foreign[16] = {};
    CHECK(IDirectSoundBuffer_SetVolume(foreign, -600) == kDSErrInvalidCall);
    CHECK(IDirectSoundBuffer_SetHeadroom(foreign, 3) == kDSErrInvalidCall);
    IDirectSoundBuffer_Release(buffer);
    IDirectSound_Release(ds);
}

TEST_CASE("AddRef counts references on a DirectSound object and on a buffer, and refuses a foreign pointer") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);   // created with one reference
    CHECK(IDirectSound_AddRef(ds) == 2);
    CHECK(IDirectSound_AddRef(ds) == 3);
    CHECK(IDirectSound_Release(ds) == 2);
    CHECK(IDirectSound_Release(ds) == 1);

    void* buffer = create_buffer(ds);
    CHECK(IDirectSoundBuffer_AddRef(buffer) == 2);
    CHECK(IDirectSoundBuffer_AddRef(buffer) == 3);
    CHECK(IDirectSoundBuffer_Release(buffer) == 2);
    CHECK(IDirectSoundBuffer_Release(buffer) == 1);

    uint32_t foreign[16] = {};
    CHECK(IDirectSound_AddRef(foreign) == 0);
    CHECK(IDirectSoundBuffer_AddRef(foreign) == 0);
    CHECK(IDirectSound_AddRef(buffer) == 0);   // a buffer is not a DirectSound object
    CHECK(IDirectSoundBuffer_AddRef(ds) == 0);

    CHECK(IDirectSoundBuffer_Release(buffer) == 0);
    CHECK(IDirectSound_Release(ds) == 0);
}

TEST_CASE("DirectSoundDoWork and dsound__FUN_0019E523 do nothing and change nothing") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    void* buffer = create_buffer(ds);
    // Called every frame (0x00168596) and once at startup (0x001684B7). They take no arguments and return nothing.
    DirectSoundDoWork();
    dsound__FUN_0019E523();
    DirectSoundDoWork();
    CHECK(IDirectSound_AddRef(ds) == 2);   // the object is untouched and still valid
    CHECK(IDirectSound_Release(ds) == 1);
    DWORD status = 1;
    CHECK(IDirectSoundBuffer_GetStatus(buffer, &status) == kDS_OK);
    CHECK(status == 0);
    IDirectSoundBuffer_Release(buffer);
    IDirectSound_Release(ds);
}
