#pragma once
// Maps the host's --gxm-* options onto rhi::GpuOptions (spec M17-D22). Both hosts call it before creating a backend;
// every backend but gxm ignores the fields, so it is safe to call unconditionally.
#include "cli.h"
#include "rhi/rhi.h"

namespace host {

inline void apply_gxm_options(const Options& options, rhi::GpuOptions& gpu) {
    gpu.gxm_strict_bank = options.gxm_strict_bank;
    gpu.gxm_gles2_compat = options.gxm_gles2_compat;
    gpu.gxm_bank_path = options.gxm_bank_path;
    gpu.gxm_miss_path = options.gxm_miss_path;
    gpu.gxm_quantize_lod_bias = options.gxm_quantize_lod_bias;
    gpu.gxm_half_chains = options.gxm_half_chains;
    gpu.gxm_drop_depth_store = options.gxm_drop_depth_store;
    gpu.gxm_alpha_one_targets = options.gxm_alpha_one_targets;
}

}  // namespace host
