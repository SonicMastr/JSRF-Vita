// PatcherBackend over libgxm's shader patcher.
#pragma once

#include <psp2/gxm.h>

#include "programs.h"

namespace jet2::gxm {

// The patcher is the device's: it owns the memory the patcher was created with (sceGxmShaderPatcherCreate, SDK Graphics
// Internals Guide 4.2) and destroys it after the ProgramCache.
class GxmPatcher : public PatcherBackend {
public:
    explicit GxmPatcher(SceGxmShaderPatcher* patcher) : patcher_(patcher) {}

    bool register_program(const void* gxp, uint32_t size, uintptr_t* id) override;
    void* create_vertex_program(uintptr_t id, const VertexPatch& patch) override;
    void* create_fragment_program(uintptr_t id, const FragmentPatch& patch) override;
    void release_vertex_program(void* program) override;
    void release_fragment_program(void* program) override;
    void unregister_program(uintptr_t id) override;

    // The code of the last libgxm call that failed, SCE_OK (0) if none has.
    int last_error() const { return last_error_; }

private:
    bool succeeded(int result);

    SceGxmShaderPatcher* patcher_;
    int last_error_ = 0;
};

}  // namespace jet2::gxm
