#include "util/file.h"

#include <fstream>
#include <iterator>

namespace host {
namespace {

template <typename Container>
bool read_all(const std::filesystem::path& path, Container& out, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot open " + path.string();
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (f.bad()) {
        err = "read error on " + path.string();
        return false;
    }
    return true;
}

}  // namespace

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string& err) {
    return read_all(path, out, err);
}

bool read_text_file(const std::filesystem::path& path, std::string& out, std::string& err) {
    return read_all(path, out, err);
}

}  // namespace host
