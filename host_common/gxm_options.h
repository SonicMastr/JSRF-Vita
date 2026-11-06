#pragma once
// Maps the host's --gxm-* options, and --cache-opaque-scan, onto rhi::GpuOptions (spec M17-D22). Both hosts call it
// before creating a backend; a backend ignores the fields it has no use for (--gxm-headroom-bytes is not one: it is
// the host's own, read from Options), so it is safe to call unconditionally.
#include "cli.h"
#include "rhi/rhi.h"

namespace host {

inline void apply_gxm_options(const Options& options, rhi::GpuOptions& gpu) {
    gpu.gxm_strict_bank = options.gxm_strict_bank;
    gpu.gxm_deterministic = options.deterministic;   // M17-D11: any bank miss is fatal in a deterministic run
    gpu.gxm_gles2_compat = options.gxm_gles2_compat;
    gpu.gxm_bank_path = options.gxm_bank_path;
    gpu.gxm_miss_path = options.gxm_miss_path;
    gpu.gxm_quantize_lod_bias = options.gxm_quantize_lod_bias;
    gpu.gxm_half_chains = options.gxm_half_chains;
    gpu.gxm_drop_depth_store = options.gxm_drop_depth_store;
    gpu.gxm_alpha_one_targets = options.gxm_alpha_one_targets;
    gpu.gxm_display_queue = options.gxm_display_queue;
    gpu.gxm_scope_windows = options.gxm_scope_windows;
    gpu.gxm_gpu_live = options.gxm_gpu_live;
    gpu.gxm_resident_mirror = options.gxm_resident_mirror;
    gpu.gxm_validate = options.gxm_validate;
    gpu.gxm_native_vertex_math = options.gxm_native_vertex_math;
    gpu.cache_opaque_scan = options.cache_opaque_scan;
}

}  // namespace host
