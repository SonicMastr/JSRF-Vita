#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "cli.h"

namespace {

struct OptionFile {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("jsrf_options_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cfg");

    explicit OptionFile(const std::string& contents) {
        std::ofstream file(path, std::ios::binary);
        file << contents;
        REQUIRE(file.good());
    }

    ~OptionFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

std::optional<host::Options> parse(std::vector<std::string> args, std::string& err) {
    std::vector<char*> argv;
    for (std::string& arg : args) argv.push_back(arg.data());
    return host::parse_cli(int(argv.size()), argv.data(), "bin", err);
}

}  // namespace

TEST_CASE("option file: values preserve spaces and blank lines and comments are ignored") {
    const OptionFile file("# Vita run\r\n\r\n  # comment\r\n--xbe game files/default.xbe\r\n"
                          "--run-for 60\r\n--renderer null\r\n--mute\r\n");
    std::string err;
    const auto options = parse({"jsrf", "--options", file.path.string()}, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->xbe == "game files/default.xbe");
    CHECK(options->data == "game files");
    CHECK(options->run_for_seconds == 60);
    CHECK(options->renderer == host::Renderer::Null);
    CHECK(options->mute);
}

TEST_CASE("option file: experimental GPU vertices is a flag in the Vita configuration") {
    const OptionFile file("--xbe d.xbe\n--renderer gles2\n--gpu-vertices\n");
    std::string err;
    const auto options = parse({"jsrf","--options",file.path.string()},err);
    REQUIRE_MESSAGE(bool(options),err);
    CHECK(options->gpu_vertices);
    const OptionFile invalid("--xbe d.xbe\n--renderer gles2\n--gpu-vertices yes\n");
    CHECK_FALSE(parse({"jsrf","--options",invalid.path.string()},err));
}

TEST_CASE("option file: --stock-clocks is a flag in the Vita configuration (spec M16-D10)") {
    const OptionFile file("--xbe d.xbe\n--stock-clocks\n");
    std::string err;
    const auto options = parse({"jsrf","--options",file.path.string()},err);
    REQUIRE_MESSAGE(bool(options),err);
    CHECK(options->stock_clocks);
    const OptionFile invalid("--xbe d.xbe\n--stock-clocks yes\n");
    CHECK_FALSE(parse({"jsrf","--options",invalid.path.string()},err));
}

TEST_CASE("Vita entry: a missing config uses device paths and GLES2") {
    const OptionFile file("");
    std::string err;
    const auto options = host::parse_vita_cli(0, nullptr, file.path.string() + ".missing", err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->xbe == "ux0:data/jsrf/game/default.xbe");
    CHECK(options->data == "ux0:data/jsrf/game");
    CHECK(options->userdata == "ux0:data/jsrf/userdata");
    CHECK(options->log_file == "ux0:data/jsrf/jsrf.log");
    CHECK(options->symbols == "app0:/symbols");
    CHECK(options->renderer == host::Renderer::Gles2);
}

TEST_CASE("Vita entry: TMServer's SELF path precedes explicit options") {
    OptionFile config("--renderer null\n");
    const char* arguments[] = {"eboot.bin", "host0:C:\\Local\\native\\eboot.bin", "--run-for", "1"};
    std::string err;
    auto argv = std::vector<char*>{};
    for (const char* argument : arguments) argv.push_back(const_cast<char*>(argument));
    const auto options = host::parse_vita_cli(int(argv.size()), argv.data(), config.path, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->run_for_seconds == 1);
    arguments[1] = "unexpected.bin";
    argv[1] = const_cast<char*>(arguments[1]);
    CHECK_FALSE(host::parse_vita_cli(int(argv.size()), argv.data(), config.path, err));
    CHECK(err.find("unknown argument unexpected.bin") != std::string::npos);
}

TEST_CASE("Vita entry: config overrides defaults, option files override config, and argv wins") {
    const OptionFile config("--xbe custom/default.xbe\n--renderer null\n--run-for 60\n");
    const OptionFile extra("--run-for 40\n--renderer gles2\n");
    std::vector<std::string> args{"jsrf", "--run-for", "20", "--options", extra.path.string()};
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    std::string err;
    const auto options = host::parse_vita_cli(int(argv.size()), argv.data(), config.path, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->xbe == "custom/default.xbe");
    CHECK(options->run_for_seconds == 20);
    CHECK(options->renderer == host::Renderer::Gles2);
}

TEST_CASE("Vita entry: malformed implicit config is reported") {
    const OptionFile config("--run-for nope\n");
    std::string err;
    CHECK_FALSE(host::parse_vita_cli(0, nullptr, config.path, err));
    CHECK(err.find("--run-for") != std::string::npos);
}

TEST_CASE("option file: explicit arguments win even when the file option appears last") {
    const OptionFile file("--xbe file.xbe\n--run-for 60\n--renderer gles2\n");
    std::string err;
    const auto options = parse({"jsrf", "--xbe", "explicit.xbe", "--run-for", "30", "--renderer", "null",
                                "--options", file.path.string()}, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->xbe == "explicit.xbe");
    CHECK(options->run_for_seconds == 30);
    CHECK(options->renderer == host::Renderer::Null);
}

TEST_CASE("option file: later files override earlier files and flags reach the normal validator") {
    const OptionFile first("--xbe file.xbe\n--run-for 60\n");
    const OptionFile second("--run-for 20\n--deterministic\n--unpaced\n--replacements none\n");
    std::string err;
    auto options = parse({"jsrf", "--options", first.path.string(), "--options", second.path.string()}, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->run_for_seconds == 20);
    CHECK(options->deterministic);
    CHECK(options->unpaced);
    CHECK(options->replacements == "none");

    const OptionFile invalid("--xbe file.xbe\n--unpaced\n");
    CHECK_FALSE(parse({"jsrf", "--options", invalid.path.string()}, err));
    CHECK(err.find("--deterministic") != std::string::npos);
}

TEST_CASE("option file: absent optional file is allowed and an unreadable path fails") {
    const OptionFile file("");
    const auto missing = file.path.string() + ".missing";
    std::string err;
    CHECK(parse({"jsrf", "--options", missing, "--xbe", "file.xbe"}, err));
    CHECK_FALSE(parse({"jsrf", "--options", std::filesystem::temp_directory_path().string(), "--xbe", "file.xbe"}, err));
    CHECK_FALSE(err.empty());
    CHECK_FALSE(parse({"jsrf", "--xbe", "file.xbe", "--options"}, err));
    CHECK(err.find("--options") != std::string::npos);
}

TEST_CASE("option file: includes and malformed lines fail with the file and line number") {
    const OptionFile nested("# first line\n--options another.cfg\n");
    std::string err;
    CHECK_FALSE(parse({"jsrf", "--options", nested.path.string(), "--xbe", "file.xbe"}, err));
    CHECK(err.find(nested.path.string()) != std::string::npos);
    CHECK(err.find(":2:") != std::string::npos);

    const OptionFile malformed("# first line\nrun-for 60\n");
    CHECK_FALSE(parse({"jsrf", "--options", malformed.path.string(), "--xbe", "file.xbe"}, err));
    CHECK(err.find(malformed.path.string()) != std::string::npos);
    CHECK(err.find(":2:") != std::string::npos);
}

TEST_CASE("option file: a value named --options is not read as an include") {
    std::string err;
    const auto options = parse({"jsrf", "--xbe", "file.xbe", "--log", "--options"}, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->log_file == "--options");
}

TEST_CASE("option file: a line cannot hold two flags or a valueless path option") {
    const OptionFile flags("--xbe file.xbe\n--mute --hidden-window\n");
    std::string err;
    CHECK_FALSE(parse({"jsrf", "--options", flags.path.string()}, err));
    CHECK(err.find(flags.path.string()) != std::string::npos);

    const OptionFile no_value("--xbe\n--mute\n");
    CHECK_FALSE(parse({"jsrf", "--options", no_value.path.string()}, err));
    CHECK(err.find(no_value.path.string()) != std::string::npos);
}

TEST_CASE("option file: the reader appends complete files and leaves arguments intact on failure") {
    const OptionFile file("\xEF\xBB\xBF# UTF-8 config\n\t--xbe\tux0:data/jsrf/game/default.xbe\n--renderer gles2\n");
    std::vector<std::string> arguments{"jsrf"};
    std::string err;
    REQUIRE_MESSAGE(host::read_option_file(file.path, arguments, err), err);
    CHECK(arguments == std::vector<std::string>{"jsrf", "--xbe", "ux0:data/jsrf/game/default.xbe", "--renderer", "gles2"});

    const OptionFile malformed("--run-for 60\nnot-an-option\n");
    CHECK_FALSE(host::read_option_file(malformed.path, arguments, err));
    CHECK(arguments == std::vector<std::string>{"jsrf", "--xbe", "ux0:data/jsrf/game/default.xbe", "--renderer", "gles2"});
    REQUIRE(host::read_option_file(file.path.string() + ".missing", arguments, err));
    CHECK(arguments.size() == 5);
}

// Spec M16-D12: the Vita's default is 3 game ticks per shown frame, resolved after parsing so that jsrf.cfg and the
// command line may still give --catch-up (the last one wins, as for every option) and --deterministic keeps its 1.
TEST_CASE("Vita entry: catch-up defaults to 3 and is off under --deterministic") {
    const OptionFile none("");
    std::string err;
    auto options = host::parse_vita_cli(0, nullptr, none.path.string() + ".missing", err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->catch_up_ticks == 3u);

    const OptionFile deterministic("--deterministic\n--unpaced\n");
    options = host::parse_vita_cli(0, nullptr, deterministic.path, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->deterministic);
    CHECK(options->catch_up_ticks == 1u);

    // On the command line, too.
    std::vector<std::string> args{"jsrf", "--deterministic"};
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    options = host::parse_vita_cli(int(argv.size()), argv.data(), none.path.string() + ".missing", err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->catch_up_ticks == 1u);
}

TEST_CASE("Vita entry: --catch-up in jsrf.cfg or on the command line wins over the default, once, without a conflict") {
    const OptionFile config("--catch-up 2\n");
    std::string err;
    auto options = host::parse_vita_cli(0, nullptr, config.path, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->catch_up_ticks == 2u);

    std::vector<std::string> args{"jsrf", "--catch-up", "4"};
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    options = host::parse_vita_cli(int(argv.size()), argv.data(), config.path, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->catch_up_ticks == 4u);

    const OptionFile off("--catch-up 1\n");
    options = host::parse_vita_cli(0, nullptr, off.path, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->catch_up_ticks == 1u);

    // An explicit value above 1 with --deterministic is refused on the Vita as everywhere else.
    const OptionFile conflict("--catch-up 3\n--deterministic\n");
    CHECK_FALSE(host::parse_vita_cli(0, nullptr, conflict.path, err));
    CHECK(err.find("--catch-up above 1 needs normal mode") != std::string::npos);
}

TEST_CASE("option file: --catch-up is a valued option in the configuration") {
    const OptionFile file("--xbe d.xbe\n--catch-up 2\n");
    std::string err;
    auto options = parse({"jsrf", "--options", file.path.string()}, err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->catch_up_ticks == 2u);
    const OptionFile missing("--xbe d.xbe\n--catch-up\n");
    CHECK_FALSE(parse({"jsrf", "--options", missing.path.string()}, err));
}
