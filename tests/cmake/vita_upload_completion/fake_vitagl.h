#pragma once
// The fake vitaGL's state (fake_vitagl.cpp), shared with the tests. No GL types: the tests include gl_api.h, which
// vitaGL.h's macros would break.
#include <cstdint>
#include <string>
#include <vector>

struct FakeVitaGl {
    uint32_t read_binding = 77;     // the read framebuffer bound before a wait
    uint32_t draw_binding = 88;     // never changed by a wait
    uint32_t pending_error = 0;     // what glGetError (and gl::Functions::GetError) returns next
    unsigned live_allocations = 0;  // vglMemalign blocks not yet freed
    unsigned readbacks = 0;
    bool fail_allocate = false;
    bool fail_query = false;        // glGetIntegerv reports an error
    bool fail_readback = false;     // vglReadPixels reports an error
    bool fail_restore = false;      // binding framebuffer 77 back reports an error
    // The source the fake glCompressedTexImage2D was handed, and what it held then: a readback while it is live
    // checks that it still holds those bytes, and freeing it requires two readbacks since the upload.
    const void* upload_source = nullptr;
    std::vector<uint8_t> upload_bytes;
    unsigned readbacks_at_upload = 0;
    std::vector<std::string> events;
};

extern FakeVitaGl fake;
