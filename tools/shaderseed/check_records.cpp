// Checks prepared shader-cache records with the device's own decoder (libs/rhi/src/gles2/program_cache.cpp), built for
// the PC. README "Preparing the Vita's shader cache offline" builds it:
//
//   g++ -std=c++17 -O1 -static -I libs/rhi/src tools/shaderseed/check_records.cpp libs/rhi/src/gles2/program_cache.cpp
//       -o <folder outside the repository>/check_records
//   check_records "<driver string>" <record.bin>...
//
// For each record, what load_vita_program does before its SDK calls (program_cache_vita.cpp): the file is named by
// program_cache_key(driver, identity), decode_program_cache accepts it for that driver and identity, and the binary
// passes split_vita_program_binary and valid_vita_program_metadata for both stages. The device then also runs
// sceGxmProgramCheck and imports the program; that part needs the device. Exit 0 when every record passes.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "gles2/program_cache.h"

namespace {
bool check(const std::string& driver, const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    const std::vector<uint8_t> record{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    // The record's identity sits after its 32-byte header and driver (encode_program_cache); decode_program_cache
    // then requires the exact driver and identity, the lengths and the checksum.
    if (record.size() < 32) return false;
    const size_t driver_bytes = record[8] | record[9] << 8 | record[10] << 16 | size_t(record[11]) << 24;
    const size_t identity_bytes = record[12] | record[13] << 8 | record[14] << 16 | size_t(record[15]) << 24;
    if (32 + driver_bytes + identity_bytes > record.size()) return false;
    const std::string identity(reinterpret_cast<const char*>(record.data()) + 32 + driver_bytes, identity_bytes);
    std::vector<uint8_t> binary;
    if (!rhi::gles2::decode_program_cache(record, driver, identity, binary)) return false;
    const auto slash = path.find_last_of("/\\");
    const std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
    if (name != rhi::gles2::program_cache_key(driver, identity) + ".bin") return false;
    rhi::gles2::VitaProgramBinary stages;
    return rhi::gles2::split_vita_program_binary(binary, stages) &&
           rhi::gles2::valid_vita_program_metadata(binary, stages.vertex) &&
           rhi::gles2::valid_vita_program_metadata(binary, stages.fragment);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: check_records \"<driver string>\" <record.bin>...\n");
        return 2;
    }
    const std::string driver = argv[1];
    int failed = 0;
    for (int i = 2; i < argc; ++i) {
        if (!check(driver, argv[i])) {
            std::fprintf(stderr, "check_records: rejected %s\n", argv[i]);
            ++failed;
        }
    }
    std::printf("check_records: %d records, %d rejected\n", argc - 2, failed);
    return failed ? 1 : 0;
}
