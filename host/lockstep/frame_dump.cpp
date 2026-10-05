#include "lockstep/frame_dump.h"

#include <cstdio>
#include <fstream>

namespace host::lockstep {

bool write_frame_dump(const std::filesystem::path& dir, uint64_t frame, uint32_t tick,
                      const std::vector<Region>& regions, const GuestBytes& memory, std::string& err) {
    std::string map = "# jsrf-lockstep-dump 1\n# frame " + std::to_string(frame) + " tick " + std::to_string(tick) + "\n";
    for (const Region& region : regions) {
        const std::filesystem::path file = dir / (region.name + ".bin");
        std::ofstream out(file, std::ios::binary);
        uint64_t offset = 0;
        for (const GuestRun& run : region.runs) {
            const std::vector<uint8_t> bytes = run_bytes(region, run, memory);
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
            char line[160];
            std::snprintf(line, sizeof line, "%s 0x%08llX 0x%08X 0x%08X\n", region.name.c_str(),
                          static_cast<unsigned long long>(offset), run.address, run.size);
            map += line;
            offset += run.size;
        }
        if (!out) {
            err = "cannot write " + file.string();
            return false;
        }
    }
    std::ofstream map_file(dir / "map.txt", std::ios::binary);
    map_file << map;
    if (!map_file) {
        err = "cannot write " + (dir / "map.txt").string();
        return false;
    }
    return true;
}

}  // namespace host::lockstep
