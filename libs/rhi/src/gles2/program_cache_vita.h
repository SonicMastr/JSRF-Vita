#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include "gles2/shader_plan.h"
namespace rhi::gles2 {
using ProgramCacheLog = std::function<void(const std::string&)>;
uint32_t load_vita_program(const std::string& identity, const ProgramCacheLog& log);
void save_vita_program(uint32_t program, const std::string& identity, const ProgramCacheLog& log);
bool queue_vita_shader_plan(const ShaderPlan& plan, const ProgramCacheLog& log);
bool next_vita_shader_plan(ShaderPlan& plan, const ProgramCacheLog& log);
}
