#pragma once
#include <cstdint>
#include <functional>
#include <string>
namespace rhi::gles2 {
using ProgramCacheLog = std::function<void(const std::string&)>;
uint32_t load_vita_program(const std::string& identity, const ProgramCacheLog& log);
void save_vita_program(uint32_t program, const std::string& identity, const ProgramCacheLog& log);
}
