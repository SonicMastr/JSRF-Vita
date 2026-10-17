// gxm_smoke_collect: writes the identity files (.gxmkey) of the GXM device fixtures' programs (spec M17-D15.3; README, "The
// GXM device fixtures"). Run it on the PC with the build whose emitters the Vita build will use, then build the fixtures'
// bank from the folder with tools/gxmbank/gxmbank.py (README, "The M17 offline shader bank").
//
//   gxm_smoke_collect <identity-folder> [--verbose]
//
// The folder must exist and lie outside the repository. A second run into the same folder writes nothing new. Exit code 0
// when the whole suite ran, 1 when a frame was refused or a file could not be written, 2 for a bad command line.
// --verbose prints the checks' own progress lines (hundreds of them); the summary line is always printed.
#include <cstdio>
#include <cstring>
#include <string>

#include "collect_keys.h"
#include "gxm_build_identity.h"
#include "smoke_log.h"

int main(int argc, char** argv) {
    std::string folder;
    bool verbose = false, bad_command_line = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--verbose") == 0) verbose = true;
        else if (argv[i][0] != '-' && folder.empty()) folder = argv[i];
        else bad_command_line = true;
    }
    if (bad_command_line || folder.empty()) {
        std::fputs("usage: gxm_smoke_collect <identity-folder> [--verbose]\n", stderr);
        return 2;
    }
    if (verbose) set_smoke_log_sink([](const char* line) { std::fputs(line, stderr); });

    host::GxmIdentityCounts counts;
    std::string err;
    const bool ok = gxm_smoke::collect_fixture_keys(folder, rhi::gxm::m17::identity::kFastVertexLowering, counts, err);
    using rhi::gxm::m17::Family;
    const auto number = [&](Family family) { return static_cast<unsigned long long>(counts.keys[size_t(family)]); };
    unsigned long long keys = 0;
    for (const uint64_t count : counts.keys) keys += count;
    std::printf("gxm smoke keys: %llu distinct (nv2a-vertex %llu, fixed-vertex %llu, combiner %llu, stage %llu), "
                "%llu files written, %llu already present, %llu draws in %llu frames\n",
                keys, number(Family::Nv2aVertex), number(Family::FixedVertex), number(Family::Combiner),
                number(Family::Stage), static_cast<unsigned long long>(counts.written),
                static_cast<unsigned long long>(counts.already_present), static_cast<unsigned long long>(counts.draws),
                static_cast<unsigned long long>(counts.frames));
    if (!ok) {
        std::fprintf(stderr, "gxm_smoke_collect: %s\n", err.c_str());
        return 1;
    }
    return 0;
}
