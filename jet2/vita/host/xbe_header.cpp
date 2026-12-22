// The XBE header the decompiled XAPI reads. On the Xbox it is mapped at 0x00010000 and XAPI dereferences that number
// (XeImageHeader() in xapiinit.c, thread.c and xemodule.c; XeCertificate(), *(0x10118), in launch.c, pathmisc.c and
// xcalcsig.c). No Vita program can have memory there, so the build's copies of those units must name jet2_xbe_header
// instead of 0x00010000. Its bytes are the user's own default.xbe's: nothing of the game is stored in the program.
#include <cstdint>
#include <cstring>
#include <vector>

#include "host.h"
#include "util/file.h"
#include "xbe/xbe.h"

extern "C" {
alignas(16) unsigned char jet2_xbe_header[0x4000];
}

namespace jet2::host {
namespace {

// Offsets in the XBE header (XAPI's XBEIMAGE_HEADER, XDK/Xapi/xapiinit.c).
constexpr uint32_t kCertificatePointer = 0x118;
constexpr uint32_t kNumberOfSections = 0x11C;

constexpr uint32_t kExpectedTitleId = 0x5345000A;   // Jet Set Radio Future (NTSC-U), spec section 4
constexpr uint32_t kExpectedVersion = 1;            // certificate version, spec section 4

void put32(uint32_t offset, uint32_t value) {
    std::memcpy(jet2_xbe_header + offset, &value, sizeof value);
}

}  // namespace

bool load_xbe_header(const std::filesystem::path& xbe, std::string& err) {
    std::vector<uint8_t> file;
    if (!::host::read_file(xbe, file, err)) return false;
    ::host::xbe::Image image;
    if (!::host::xbe::parse(file, image, err)) {
        err = "XBE: " + err;
        return false;
    }
    if (image.cert.title_id != kExpectedTitleId || image.cert.version != kExpectedVersion) {
        err = "unsupported XBE: this build is Jet Set Radio Future NTSC-U (title 0x5345000A version 1)";
        return false;
    }
    if (image.size_of_headers > sizeof jet2_xbe_header || image.size_of_headers > file.size() ||
        image.cert_address < image.base || image.cert_address - image.base >= image.size_of_headers) {
        err = "XBE: its headers do not fit";
        return false;
    }
    std::memcpy(jet2_xbe_header, file.data(), image.size_of_headers);
    // The certificate pointer is followed, so it must point into this copy.
    put32(kCertificatePointer,
          uint32_t(reinterpret_cast<uintptr_t>(jet2_xbe_header)) + (image.cert_address - image.base));
    // No section of the XBE is loaded, so XGetSectionHandle must find none (nothing in the game calls it).
    put32(kNumberOfSections, 0);
    return true;
}

}  // namespace jet2::host
