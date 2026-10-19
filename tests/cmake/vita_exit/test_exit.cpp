#include "boot.h"
#include "log.h"
#include <stdexcept>

int jsrf_native_main(int argc, char** argv);
namespace {
int boot_result = 1;
bool invalid_options = false;
bool flushed = false;
struct ProcessExit { int result; };
}
namespace host {
const char* const kUsage = "test usage\n";
std::optional<Options> parse_vita_cli(int, char**, const std::filesystem::path&, std::string& err) {
    if (invalid_options) { err = "bad config"; return std::nullopt; }
    return Options{};
}
namespace native_host {
int boot(const Options&) { return boot_result; }
// Spec M18-D5: main runs boot on the render thread it creates (tests/cmake/vita_threads checks that thread).
int run_on_render_thread(const Options& options) { return boot(options); }
}
namespace log {
bool init(const std::filesystem::path&, std::string&) { return true; }
void write(Level, const char*, ...) {}
void flush() { flushed = true; }
}
}
int sceKernelExitProcess(int result) { throw ProcessExit{result}; }
extern "C" void xplat_thread_register_current(const char*) {}   // main names itself for the census (spec M18-D5)
int main() {
    // boot() can refuse startup after VitaGL maps the heap. Returning main would free mapped memory.
    for (const int result : {0, 1, 2}) {
        boot_result = result;
        flushed = false;
        try { jsrf_native_main(0, nullptr); return 1; }
        catch (const ProcessExit& exit) { if (exit.result != result || !flushed) return 2; }
    }
    invalid_options = true;
    flushed = false;
    try { jsrf_native_main(0, nullptr); return 3; }
    catch (const ProcessExit& exit) { if (exit.result != 2 || !flushed) return 4; }
    return 0;
}
