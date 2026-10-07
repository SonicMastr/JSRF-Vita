// One table-driven check of the xdsound replacements that the behaviour tests (test_cursor, test_dsound) do not
// call: the reference counts, the listener and source settings, the two do-nothing functions and
// the two stored values (SetVolume, SetHeadroom). Each row is called on a real object, which must succeed, and on a
// pointer xdsound did not create, which must be refused (DSERR_INVALIDCALL) instead of dereferenced.
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include <functional>
#include <string>
#include <vector>

#include "buffer.h"
#include "sound_support.h"
#include "spatial.h"

using namespace xdsound;
using namespace sound_test;

namespace {

struct Row {
    const char* name;
    std::function<HRESULT(xmem::GuestAddr)> call;   // takes the DirectSound object or the buffer, as the row's group says
};

// IDirectSound: the deferred-settings commit and the eight listener setters (spec M6-D6).
// Well-formed SetAllParameters structures (spec M6-D6: the sizes the game passes) with DirectSound's defaults.
const xdsound::detail::Ds3dListener kListener{0x40, {}, {}, {0, 0, 1}, {0, 1, 0}, 1.0f, 1.0f, 1.0f};
const xdsound::detail::Ds3dBuffer kSource{0x4C, {}, {}, 360, 360, {0, 0, 1}, 0, 1.0f, 1e9f, 0, 1.0f, 1.0f, 1.0f};

// The structures as the game passes them: in guest memory, which the calls below read.
template <typename T>
xmem::GuestAddr in_guest(const T& value) {
    return test_support::GuestBlock::addr(&test_support::GuestBlock::current()->object<T>(value));
}

std::vector<Row> listener_rows() {
    return {
        {"IDirectSound_CommitDeferredSettings", [](xmem::GuestAddr p) { return IDirectSound_CommitDeferredSettings(p); }},
        {"IDirectSound_SetAllParameters", [](xmem::GuestAddr p) { return IDirectSound_SetAllParameters(p, in_guest(kListener), 0); }},
        {"IDirectSound_SetDistanceFactor", [](xmem::GuestAddr p) { return IDirectSound_SetDistanceFactor(p, 1.0f, 0); }},
        {"IDirectSound_SetDopplerFactor", [](xmem::GuestAddr p) { return IDirectSound_SetDopplerFactor(p, 1.0f, 0); }},
        {"IDirectSound_SetOrientation",
         [](xmem::GuestAddr p) { return IDirectSound_SetOrientation(p, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0); }},
        {"IDirectSound_SetPosition", [](xmem::GuestAddr p) { return IDirectSound_SetPosition(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSound_SetRolloffFactor", [](xmem::GuestAddr p) { return IDirectSound_SetRolloffFactor(p, 1.0f, 0); }},
        {"IDirectSound_SetVelocity", [](xmem::GuestAddr p) { return IDirectSound_SetVelocity(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSound_SetI3DL2Listener", [](xmem::GuestAddr p) { return IDirectSound_SetI3DL2Listener(p, 0, 0); }},
    };
}

// IDirectSoundBuffer: the effect, mix and 3D source settings. SetVolume and SetHeadroom have their own test below
// because they store their value.
std::vector<Row> buffer_rows() {
    return {
        {"IDirectSoundBuffer_SetLFO", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetLFO(p, 0); }},
        {"IDirectSoundBuffer_SetEG", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetEG(p, 0); }},
        {"IDirectSoundBuffer_SetFilter", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetFilter(p, 0); }},
        {"IDirectSoundBuffer_SetMixBins", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetMixBins(p, 0); }},
        {"IDirectSoundBuffer_SetAllParameters",
         [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetAllParameters(p, in_guest(kSource), 0); }},
        {"IDirectSoundBuffer_SetConeAngles", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetConeAngles(p, 90, 180, 0); }},
        {"IDirectSoundBuffer_SetConeOrientation",
         [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetConeOrientation(p, 0.0f, 0.0f, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetConeOutsideVolume",
         [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetConeOutsideVolume(p, -600, 0); }},
        {"IDirectSoundBuffer_SetMaxDistance", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetMaxDistance(p, 100.0f, 0); }},
        {"IDirectSoundBuffer_SetMinDistance", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetMinDistance(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetMode", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetMode(p, 1, 0); }},
        {"IDirectSoundBuffer_SetPosition",
         [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetPosition(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSoundBuffer_SetVelocity",
         [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetVelocity(p, 1.0f, 2.0f, 3.0f, 0); }},
        {"IDirectSoundBuffer_SetDistanceFactor",
         [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetDistanceFactor(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetDopplerFactor", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetDopplerFactor(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetRolloffFactor", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetRolloffFactor(p, 1.0f, 0); }},
        {"IDirectSoundBuffer_SetI3DL2Source", [](xmem::GuestAddr p) { return IDirectSoundBuffer_SetI3DL2Source(p, 0, 0); }},
    };
}

xmem::GuestAddr create_buffer(KernelFixture& f, xmem::GuestAddr ds) {
    return sound_test::create_buffer(f, ds, WAVEFORMATEX{1, 2, 44100, 44100 * 4, 4, 16, 0}, 0, 0x1000);
}

// Guest memory that is not an object xdsound created: its magic is 0.
xmem::GuestAddr foreign_object(KernelFixture& f) {
    return test_support::GuestBlock::addr(f.block.bytes(64));
}

}  // namespace

TEST_CASE("every listener setting of IDirectSound succeeds on a real object and is refused on a foreign pointer") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();
    const xmem::GuestAddr foreign = foreign_object(f);
    for (const Row& row : listener_rows()) {
        INFO(row.name);
        CHECK(row.call(ds) == kDS_OK);
        CHECK(row.call(foreign) == kDSErrInvalidCall);
    }
    IDirectSound_Release(ds);
}

TEST_CASE("SetAllParameters refuses a missing structure and, like the original, reads any other without checking its size") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();
    const xmem::GuestAddr buffer = create_buffer(f, ds);
    CHECK(IDirectSound_SetAllParameters(ds, 0, 0) == kDSErrInvalidCall);
    xdsound::detail::Ds3dListener small_listener = kListener;
    small_listener.dwSize = 0x24;   // DirectSound 8's PC listener is smaller
    CHECK(IDirectSound_SetAllParameters(ds, in_guest(small_listener), 0) == kDS_OK);   // 0x001A016E does not check dwSize
    CHECK(IDirectSoundBuffer_SetAllParameters(buffer, 0, 0) == kDSErrInvalidCall);
    xdsound::detail::Ds3dBuffer small_source = kSource;
    small_source.dwSize = 0x40;
    CHECK(IDirectSoundBuffer_SetAllParameters(buffer, in_guest(small_source), 0) == kDS_OK);   // nor does 0x0019F48B
    IDirectSoundBuffer_Release(buffer);
    IDirectSound_Release(ds);
}

TEST_CASE("every effect and 3D setting of IDirectSoundBuffer succeeds on a real buffer and is refused on a foreign pointer") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();
    const xmem::GuestAddr buffer = create_buffer(f, ds);
    const xmem::GuestAddr foreign = foreign_object(f);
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
    const xmem::GuestAddr ds = create_ds();
    const xmem::GuestAddr buffer = create_buffer(f, ds);
    const detail::Buffer* state = detail::as_buffer(buffer);
    REQUIRE(state != nullptr);
    CHECK(IDirectSoundBuffer_SetVolume(buffer, -600) == kDS_OK);   // hundredths of a decibel
    CHECK(state->volume == -600);
    CHECK(IDirectSoundBuffer_SetVolume(buffer, 0) == kDS_OK);
    CHECK(state->volume == 0);
    CHECK(IDirectSoundBuffer_SetHeadroom(buffer, 3) == kDS_OK);
    CHECK(state->headroom == 3);
    const xmem::GuestAddr foreign = foreign_object(f);
    CHECK(IDirectSoundBuffer_SetVolume(foreign, -600) == kDSErrInvalidCall);
    CHECK(IDirectSoundBuffer_SetHeadroom(foreign, 3) == kDSErrInvalidCall);
    IDirectSoundBuffer_Release(buffer);
    IDirectSound_Release(ds);
}

TEST_CASE("AddRef counts references on a DirectSound object and on a buffer, and refuses a foreign pointer") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();   // created with one reference
    CHECK(IDirectSound_AddRef(ds) == 2);
    CHECK(IDirectSound_AddRef(ds) == 3);
    CHECK(IDirectSound_Release(ds) == 2);
    CHECK(IDirectSound_Release(ds) == 1);

    const xmem::GuestAddr buffer = create_buffer(f, ds);
    CHECK(IDirectSoundBuffer_AddRef(buffer) == 2);
    CHECK(IDirectSoundBuffer_AddRef(buffer) == 3);
    CHECK(IDirectSoundBuffer_Release(buffer) == 2);
    CHECK(IDirectSoundBuffer_Release(buffer) == 1);

    const xmem::GuestAddr foreign = foreign_object(f);
    CHECK(IDirectSound_AddRef(foreign) == 0);
    CHECK(IDirectSoundBuffer_AddRef(foreign) == 0);
    CHECK(IDirectSound_AddRef(buffer) == 0);   // a buffer is not a DirectSound object
    CHECK(IDirectSoundBuffer_AddRef(ds) == 0);

    CHECK(IDirectSoundBuffer_Release(buffer) == 0);
    CHECK(IDirectSound_Release(ds) == 0);
}

TEST_CASE("DirectSoundDoWork and dsound__FUN_0019E523 do nothing and change nothing") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();
    const xmem::GuestAddr buffer = create_buffer(f, ds);
    // Called every frame (0x00168596) and once at startup (0x001684B7). They take no arguments and return nothing.
    DirectSoundDoWork();
    dsound__FUN_0019E523();
    DirectSoundDoWork();
    CHECK(IDirectSound_AddRef(ds) == 2);   // the object is untouched and still valid
    CHECK(IDirectSound_Release(ds) == 1);
    DWORD status = 1;
    CHECK(IDirectSoundBuffer_GetStatus(buffer, g(&status)) == kDS_OK);
    CHECK(status == 0);
    IDirectSoundBuffer_Release(buffer);
    IDirectSound_Release(ds);
}
