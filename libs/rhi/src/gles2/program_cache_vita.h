#pragma once
#include <cstdint>
#include <string>
namespace rhi::gles2 {
uint32_t load_vita_program(const std::string& identity);
void save_vita_program(uint32_t program, const std::string& identity);
}
