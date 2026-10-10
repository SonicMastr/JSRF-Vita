#include "util/file.h"

#include <fstream>
#include <iterator>

#include "platform.h"

namespace host {
namespace {

// Shared body of read_file / read_text_file. Container is std::vector<uint8_t> or std::string.
template <typename Container>
bool read_all(const std::filesystem::path& path, Container& out, std::string& err) {
    // Binary mode: text mode would turn CRLF into LF and stop at a 0x1A byte, which corrupts an XBE.
    std::ifstream f(platform::file_path(path), std::ios::binary);
    if (!f) {
        err = "cannot open " + path.string();
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    // The iterator range stops silently at end-of-file, so only badbit (a real I/O error) is a failure here.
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
