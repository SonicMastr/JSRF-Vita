#include "gles2/shader_identity_log.h"
#include <cstdio>
#include <fstream>
#include "gles2/program_cache.h"

namespace rhi::gles2 {
std::string shader_identity_file_name(const std::string& identity) {
    return program_cache_key("JSRF shader identity v1", identity) + ".identity";
}

bool record_shader_identity(const std::string& folder, const std::string& identity, std::string& err) {
    const std::string path = folder + "/" + shader_identity_file_name(identity);
    if (std::ifstream(path, std::ios::binary).is_open()) return true;   // seen before: the name is the identity's key
    const std::string temporary = path + ".tmp";
    bool ok;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            err = "cannot write " + temporary;
            return false;
        }
        file.write(identity.data(), std::streamsize(identity.size()));
        file.close();
        ok = !file.fail();
    }
    if (ok) ok = std::rename(temporary.c_str(), path.c_str()) == 0;
    if (!ok) {
        std::remove(temporary.c_str());
        err = "cannot write " + path;
    }
    return ok;
}
}  // namespace rhi::gles2
