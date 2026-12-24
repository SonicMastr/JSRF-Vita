// The main program of the NEON tests on the Vita (device.sh builds it, with the real intrinsics): runs every test case and
// writes doctest's report to the file that ux0:data/jsrf/jet2.cfg names with --log, as the port does, so whatever starts
// the port on a devkit starts this too. The last line is "neon tests on the device: exit N".
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <psp2/kernel/processmgr.h>

#include <fstream>
#include <string>

namespace {

std::string log_path() {
    std::ifstream config("ux0:data/jsrf/jet2.cfg");
    std::string line, path;
    while (std::getline(config, line))
        if (line.compare(0, 6, "--log ") == 0) path = line.substr(6);
    while (!path.empty() && (path.back() == '\r' || path.back() == ' ')) path.pop_back();
    return path;
}

}  // namespace

int main() {
    std::ofstream log(log_path());
    doctest::Context context;
    context.setCout(&log);
    context.setOption("no-colors", true);
    context.setOption("no-path-filenames", true);
    const int result = context.run();
    log << "neon tests on the device: exit " << result << std::endl;
    log.close();
    sceKernelExitProcess(result);
}
