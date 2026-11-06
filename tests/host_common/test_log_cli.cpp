#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <vector>
#include <string>

#include "cli.h"
#include "gxm_options.h"
#include "log.h"
#include "../support/temp_path.h"

TEST_CASE("log lines carry time, thread and level") {
    CHECK(host::log::format_line(1234, 77, host::log::Level::Error, "TRAP x") == "[1234][77] ERROR: TRAP x");
    CHECK(host::log::format_line(0, 1, host::log::Level::Info, "hi") == "[0][1] INFO: hi");
}

TEST_CASE("parse_cli: RHI census is an explicit null-renderer observer") {
    char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--rhi-census",
         a4[] = "census.json", a5[] = "--renderer", a6[] = "null";
    char* args[] = {a0,a1,a2,a3,a4,a5,a6};
    std::string err;
    auto options = host::parse_cli(7, args, ".", err);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->rhi_census == "census.json");
    CHECK_FALSE(options->gpu_vertices);
    CHECK_FALSE(host::parse_cli(5, args, ".", err));
    CHECK(err.find("requires --renderer null") != std::string::npos);
    CHECK_FALSE(host::parse_cli(4, args, ".", err));
    CHECK(err.find("needs a value") != std::string::npos);
    args[4] = a2;
    CHECK_FALSE(host::parse_cli(7, args, ".", err));
    CHECK(err.find("different file") != std::string::npos);
}

TEST_CASE("parse_cli: --data defaults to the XBE's folder, which is the current folder for a bare filename") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        // `jsrf --xbe default.xbe`: parent_path() of a bare filename is empty, but the host refuses a --data folder
        // that does not exist, and an empty path does not name one.
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->data == ".");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "game/default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->data == "game");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "../game/default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->data == "../game");
    }
}

TEST_CASE("parse_cli applies defaults and validates flags") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "D:/game/default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->xbe == "D:/game/default.xbe");
        CHECK(o->data == "D:/game");
        CHECK(o->userdata == exe / "userdata");
        CHECK(o->log_file == exe / "jsrf.log");
        CHECK(o->symbols == exe / "symbols");
        CHECK_FALSE(o->check_layout);
    }
    {
        char a0[] = "jsrf", a1[] = "--check-layout";
        char* argv[] = {a0, a1};
        auto o = host::parse_cli(2, argv, exe, err);
        REQUIRE(o);
        CHECK(o->check_layout);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--log", a4[] = "out.log", a5[] = "--symbols",
             a6[] = "syms", a7[] = "--data", a8[] = "media", a9[] = "--userdata", a10[] = "ud";
        char* argv[] = {a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10};
        auto o = host::parse_cli(11, argv, exe, err);
        REQUIRE(o);
        CHECK(o->log_file == "out.log");
        CHECK(o->symbols == "syms");
        CHECK(o->data == "media");
        CHECK(o->userdata == "ud");
    }
    {
        char a0[] = "jsrf";
        char* argv[] = {a0};
        CHECK_FALSE(host::parse_cli(1, argv, exe, err));
        CHECK(err.find("--xbe") != std::string::npos);
    }
    {
        char a0[] = "jsrf", a1[] = "--bogus";
        char* argv[] = {a0, a1};
        CHECK_FALSE(host::parse_cli(2, argv, exe, err));
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe";
        char* argv[] = {a0, a1};
        CHECK_FALSE(host::parse_cli(2, argv, exe, err));   // missing value
    }
}

TEST_CASE("write_crash and write put complete lines in the log file") {
    const test_support::TempDir temp_dir("log_crash");
    const auto path = temp_dir.path() / "crash.log";
    std::string err;
    REQUIRE_MESSAGE(host::log::init(path, err), err);
    host::log::write(host::log::Level::Info, "before %d", 7);
    host::log::write_crash("CRASH code 0x%08X", 0xC0000005u);
    host::log::flush();

    // The log is opened with read sharing, so we can read it while it is still open.
    std::ifstream in(path, std::ios::binary);
    std::stringstream contents;
    contents << in.rdbuf();
    const std::string text = contents.str();
    in.close();  // an open reader would block the delete below

    // Prefix is "[<ms>][<tid>] ", so check the level+message tail of each line and their order.
    const size_t info_at = text.find("] INFO: before 7\n");
    const size_t crash_at = text.find("] ERROR: CRASH code 0xC0000005\n");
    CHECK(info_at != std::string::npos);
    CHECK(crash_at != std::string::npos);
    CHECK(info_at < crash_at);  // write_crash flushed the earlier buffered line first

    // Release the temp file (re-pointing the logger at NUL closes it) so it can be deleted.
    REQUIRE_MESSAGE(host::log::init("NUL", err), err);
}

TEST_CASE("parse_cli reads --hidden-window and --run-for") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--hidden-window", a4[] = "--run-for", a5[] = "45";
        char* argv[] = {a0, a1, a2, a3, a4, a5};
        auto o = host::parse_cli(6, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->hidden_window);
        CHECK(o->run_for_seconds == 45);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE(o);
        CHECK_FALSE(o->hidden_window);
        CHECK(o->run_for_seconds == 0);   // run until the guest stops or the window closes
    }
    for (const char* bad : {"0", "-3", "abc", "86401"}) {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--run-for";
        std::string value = bad;
        char* argv[] = {a0, a1, a2, a3, value.data()};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--run-for needs a whole number of seconds from 1 to 86400");
    }
}

TEST_CASE("parse_cli reads --probe-frames and --probe-dir") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const std::string existing = std::filesystem::temp_directory_path().string();
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-frames", a4[] = "1500,2700,3000",
             a5[] = "--probe-dir";
        std::string dir = existing;
        char* argv[] = {a0, a1, a2, a3, a4, a5, dir.data()};
        auto o = host::parse_cli(7, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->probe_frames == std::vector<uint64_t>{1500, 2700, 3000});
        CHECK(o->probe_dir == existing);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE(o);
        CHECK(o->probe_frames.empty());   // no probes
        CHECK(o->probe_dir.empty());      // no images saved
    }
    for (const char* bad : {"", "12,,3", "a", "-1", "7,", ",7", "1 2", "0x10"}) {
        CAPTURE(bad);
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-frames";
        std::string value = bad;
        char* argv[] = {a0, a1, a2, a3, value.data()};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--probe-frames needs a comma-separated list of frame numbers");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-frames";
        char* argv[] = {a0, a1, a2, a3};
        CHECK_FALSE(host::parse_cli(4, argv, exe, err).has_value());   // the list is missing
        CHECK(err == "--probe-frames needs a comma-separated list of frame numbers");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-dir", a4[] = "Z:/jsrf/no/such/folder";
        char* argv[] = {a0, a1, a2, a3, a4};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--probe-dir: folder does not exist");
    }
}

TEST_CASE("parse_cli reads --input-script and --record") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const test_support::TempDir temp_dir("cli_input");
    const std::filesystem::path script = temp_dir.path() / "script.txt";
    std::ofstream(script, std::ios::binary) << "1 0 START\n";
    const std::string script_text = script.string();
    const std::string record_text = (temp_dir.path() / "record.txt").string();
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--input-script", a5[] = "--record";
        std::string s = script_text, r = record_text;
        char* argv[] = {a0, a1, a2, a3, s.data(), a5, r.data()};
        auto o = host::parse_cli(7, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->input_script == script);
        CHECK(o->record == std::filesystem::path(record_text));
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE(o);
        CHECK(o->input_script.empty());   // live input
        CHECK(o->record.empty());         // no recording
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--input-script", a4[] = "Z:/jsrf/no/such/script.txt";
        char* argv[] = {a0, a1, a2, a3, a4};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--input-script: file does not exist");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--input-script";
        char* argv[] = {a0, a1, a2, a3};
        CHECK_FALSE(host::parse_cli(4, argv, exe, err).has_value());
        CHECK(err == "--input-script needs a value");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--record", a4[] = "Z:/jsrf/no/such/folder/rec.txt";
        char* argv[] = {a0, a1, a2, a3, a4};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--record: folder does not exist");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--record";
        char* argv[] = {a0, a1, a2, a3};
        CHECK_FALSE(host::parse_cli(4, argv, exe, err).has_value());
        CHECK(err == "--record needs a value");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--input-script", a5[] = "--record";
        std::string s = script_text, r = script_text;
        char* argv[] = {a0, a1, a2, a3, s.data(), a5, r.data()};
        CHECK_FALSE(host::parse_cli(7, argv, exe, err).has_value());
        CHECK(err == "--record must name a different file than --input-script");
    }
}

TEST_CASE("parse_cli reads --deterministic and --unpaced, and --unpaced needs --deterministic (spec M4b-D3)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--deterministic", a4[] = "--unpaced";
        char* argv[] = {a0, a1, a2, a3, a4};
        auto o = host::parse_cli(5, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->deterministic);
        CHECK(o->unpaced);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK_FALSE(o->deterministic);
        CHECK_FALSE(o->unpaced);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--unpaced";
        char* argv[] = {a0, a1, a2, a3};
        CHECK_FALSE(host::parse_cli(4, argv, exe, err));
        CHECK(err == "--unpaced needs --deterministic");
    }
}

TEST_CASE("parse_cli reads the lockstep options and their rules (spec M4b-D11, amendment A8)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    const test_support::TempDir temp_dir("cli_lockstep");
    const std::filesystem::path dir = temp_dir.path();
    std::ofstream(dir / "reference.txt") << "x";
    const std::string log = (dir / "h.txt").string(), reference = (dir / "reference.txt").string(), folder = dir.string();
    std::string err;
    {
        std::vector<std::string> args = {"jsrf", "--xbe", "default.xbe", "--deterministic", "--hash-log", log,
                                         "--hash-compare", reference, "--poke", "0x0022E58C=0x12345678@3000",
                                         "--dump-frame", "3000", "--dump-dir", folder};
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        auto o = host::parse_cli(int(argv.size()), argv.data(), exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->hash_log == log);
        CHECK(o->hash_compare == reference);
        REQUIRE(o->pokes.size() == 1);
        CHECK(o->pokes[0].frame == 3000);
        CHECK(o->dump_frame == std::optional<uint64_t>(3000));
        CHECK(o->dump_dir == folder);
    }
    const auto refused = [&](std::vector<std::string> args, const std::string& message) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        CHECK_FALSE(host::parse_cli(int(argv.size()), argv.data(), exe, err));
        CHECK(err == message);
    };
    refused({"jsrf", "--xbe", "d.xbe", "--poke", "0x0022E58C=0x1@5"}, "--poke needs --deterministic");
    refused({"jsrf", "--xbe", "d.xbe", "--deterministic", "--dump-frame", "5"}, "--dump-frame or --tick-dump and --dump-dir go together");
    refused({"jsrf", "--xbe", "d.xbe", "--dump-frame", "5", "--dump-dir", folder}, "--dump-frame needs --deterministic");
    refused({"jsrf", "--xbe", "d.xbe", "--deterministic", "--hash-compare", (dir / "missing.txt").string()},
            "--hash-compare: file does not exist");
    refused({"jsrf", "--xbe", "d.xbe", "--deterministic", "--hash-log", reference, "--hash-compare", reference},
            "--hash-log must name a different file than --hash-compare");
    refused({"jsrf", "--xbe", "d.xbe", "--deterministic", "--poke", "0x0022E58C=1@5"},
            "--poke needs <address>=<dword>@<frame> or *<pointer>+<offset>=<dword>@<frame>, for example "
            "0x0022E58C=0x12345678@3000");
    // Every lockstep option needs --deterministic (amendment A8 as ruled in Task 7 fix round 1): in normal mode the
    // heap pages would be read while other guest threads may free them.
    refused({"jsrf", "--xbe", "d.xbe", "--hash-log", log}, "--hash-log needs --deterministic");
    refused({"jsrf", "--xbe", "d.xbe", "--hash-compare", reference}, "--hash-compare needs --deterministic");
    refused({"jsrf", "--xbe", "d.xbe", "--hash-compare", (dir / "missing.txt").string()},
            "--hash-compare needs --deterministic");
    std::vector<std::string> deterministic_log = {"jsrf", "--xbe", "d.xbe", "--deterministic", "--hash-log", log};
    std::vector<char*> argv;
    for (std::string& a : deterministic_log) argv.push_back(a.data());
    CHECK(host::parse_cli(int(argv.size()), argv.data(), exe, err));
    std::filesystem::remove_all(dir);
}

TEST_CASE("parse_cli reads --mute and --audio-dump, whose folder must exist (spec M6-D7, criterion 3)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const test_support::TempDir temp_dir("cli_audio_dump");
    const std::string dump = (temp_dir.path() / "out.wav").string();
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--mute", a4[] = "--audio-dump";
        std::string d = dump;
        char* argv[] = {a0, a1, a2, a3, a4, d.data()};
        auto o = host::parse_cli(6, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->mute);
        CHECK(o->audio_dump == std::filesystem::path(dump));
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK_FALSE(o->mute);
        CHECK(o->audio_dump.empty());
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--audio-dump",
             a4[] = "Z:/jsrf/no/such/folder/out.wav";
        char* argv[] = {a0, a1, a2, a3, a4};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err));
        CHECK(err == "--audio-dump: folder does not exist");
    }
}

TEST_CASE("parse_cli reads --replacements: a file that exists, or none (spec M7-D6)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--replacements", a4[] = "none";
        char* argv[] = {a0, a1, a2, a3, a4};
        auto o = host::parse_cli(5, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->replacements == "none");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->replacements.empty());   // the default set
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--replacements", a4[] = "Z:/no/such/list.txt";
        char* argv[] = {a0, a1, a2, a3, a4};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err));
        CHECK(err == "--replacements: file does not exist");
    }
}

TEST_CASE("parse_cli reads --ab and --ab-every, which need --deterministic (spec M7 criterion 3)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        return host::parse_cli(int(argv.size()), argv.data(), exe, err);
    };
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--ab", "rng_seed,rng_next_unit", "--ab-every", "8"});
    REQUIRE_MESSAGE(o, err);
    CHECK(o->ab == std::vector<std::string>{"rng_seed", "rng_next_unit"});
    CHECK(o->ab_every == 8u);
    o = parse({"jsrf", "--xbe", "d.xbe"});
    REQUIRE_MESSAGE(o, err);
    CHECK(o->ab.empty());
    CHECK(o->ab_every == 64u);   // the default
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--ab", "rng_seed"}));
    CHECK(err == "--ab needs --deterministic");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--ab", "rng_seed,,x"}));
    CHECK(err == "--ab needs a comma-separated list of replacement names");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--ab", "rng_seed", "--ab-every", "0"}));
    CHECK(err == "--ab-every needs a whole number from 1 to 4294967295");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--ab", "rng_seed", "--ab-every", "4294967296"}));
    CHECK(err == "--ab-every needs a whole number from 1 to 4294967295");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--ab", "rng_seed", "--ab-every", "+8"}));
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--ab-every", "4"}));
    CHECK(err == "--ab-every needs --ab");
}

TEST_CASE("parse_cli reads --stack-scrub, which needs --deterministic (spec M11-D8)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        return host::parse_cli(int(argv.size()), argv.data(), exe, err);
    };
    std::optional<host::Options> o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--stack-scrub"});
    REQUIRE(o);
    CHECK(o->stack_scrub);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe"})->stack_scrub);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--stack-scrub"}));
    CHECK(err == "--stack-scrub needs --deterministic");
}

TEST_CASE("parse_cli reads --renderer: sdlgpu (the default), gles2 (spec M13 §3) or null (spec M14 Task 13)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        return host::parse_cli(int(argv.size()), argv.data(), exe, err);
    };
    CHECK(parse({"jsrf", "--xbe", "d.xbe"})->renderer == host::Renderer::SdlGpu);
    CHECK(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "sdlgpu"})->renderer == host::Renderer::SdlGpu);
    CHECK(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2"})->renderer == host::Renderer::Gles2);
    CHECK(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "null"})->renderer == host::Renderer::Null);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "vulkan"}));
    CHECK(err == "--renderer needs sdlgpu, gles2 or null");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer"}));
    CHECK(err == "--renderer needs sdlgpu, gles2 or null");
}

TEST_CASE("parse_cli enables experimental GPU vertices only with a supported renderer") {
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (auto& arg : args) argv.push_back(arg.data());
        return host::parse_cli(int(argv.size()),argv.data(),"C:/jsrf/bin",err);
    };
    auto options = parse({"jsrf","--xbe","d.xbe","--renderer","gles2"});
    REQUIRE(bool(options)); CHECK_FALSE(options->gpu_vertices);
    options = parse({"jsrf","--xbe","d.xbe","--gpu-vertices","--renderer","gles2"});
    REQUIRE_MESSAGE(bool(options),err); CHECK(options->gpu_vertices);
    CHECK_FALSE(parse({"jsrf","--xbe","d.xbe","--gpu-vertices"}));
    CHECK(err == "--gpu-vertices currently requires --renderer gles2");
    CHECK_FALSE(parse({"jsrf","--xbe","d.xbe","--renderer","null","--gpu-vertices"}));
    CHECK(err == "--gpu-vertices currently requires --renderer gles2");
}

TEST_CASE("parse_cli reads --shader-identities: an existing folder, with the GLES2 renderer only") {
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (auto& arg : args) argv.push_back(arg.data());
        return host::parse_cli(int(argv.size()), argv.data(), "C:/jsrf/bin", err);
    };
    const std::string existing = std::filesystem::temp_directory_path().string();
    auto options = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2"});
    REQUIRE(bool(options));
    CHECK(options->shader_identity_dir.empty());   // off by default
    options = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--shader-identities", existing});
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->shader_identity_dir == existing);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--shader-identities", "Z:/jsrf/no/such"}));
    CHECK(err == "--shader-identities: folder does not exist");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--shader-identities"}));
    CHECK(err == "--shader-identities: folder does not exist");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--shader-identities", existing}));
    CHECK(err == "--shader-identities requires --renderer gles2");
}

TEST_CASE("parse_cli keeps the device's clocks only with --stock-clocks (spec M16-D10)") {
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (auto& arg : args) argv.push_back(arg.data());
        return host::parse_cli(int(argv.size()), argv.data(), "C:/jsrf/bin", err);
    };
    auto options = parse({"jsrf", "--xbe", "d.xbe"});
    REQUIRE(bool(options));
    CHECK_FALSE(options->stock_clocks);
    options = parse({"jsrf", "--xbe", "d.xbe", "--stock-clocks"});
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->stock_clocks);
}

TEST_CASE("parse_cli reads --recompiled, which needs --deterministic (spec M13-D11)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        return host::parse_cli(int(argv.size()), argv.data(), exe, err);
    };
    std::optional<host::Options> o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--recompiled", "all"});
    REQUIRE(o);
    CHECK(o->recompiled == "all");
    o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--recompiled", "f_0003CA20,f_00039BE0"});
    REQUIRE(o);
    CHECK(o->recompiled == "f_0003CA20,f_00039BE0");
    CHECK(parse({"jsrf", "--xbe", "d.xbe"})->recompiled.empty());
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--recompiled", "all"}));
    CHECK(err == "--recompiled needs --deterministic");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--recompiled"}));
    CHECK(err == "--recompiled needs a value");
}

TEST_CASE("parse_cli names the hybrid-only options a command line uses, once each, in order (spec M14-D9)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        return host::parse_cli(int(argv.size()), argv.data(), exe, err);
    };
    // Options both hosts have: none named. --replacements chooses the decompiled functions on either host (the native
    // host's overrides, spec M14-D11).
    std::optional<host::Options> o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--unpaced", "--mute",
                                            "--run-for", "30", "--renderer", "gles2", "--replacements", "none"});
    REQUIRE_MESSAGE(o, err);
    CHECK(o->hybrid_only_options.empty());
    // The options that patch or run x86 code are parsed and checked as before, and named for a host to refuse.
    o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--recompiled", "all", "--stack-scrub", "--ab", "rng_seed",
               "--ab-every", "1", "--replacements", "none", "--stack-scrub"});
    REQUIRE_MESSAGE(o, err);
    CHECK(o->hybrid_only_options == std::vector<std::string>{"--recompiled", "--stack-scrub", "--ab", "--ab-every"});
    o = parse({"jsrf", "--check-layout"});
    REQUIRE_MESSAGE(o, err);
    CHECK(o->hybrid_only_options == std::vector<std::string>{"--check-layout"});
}

TEST_CASE("parse_cli reads the draw-tick developer options, which need --deterministic (spec M16-D12)") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path();
    std::string err;
    const auto parse = [&](std::vector<std::string> args) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        return host::parse_cli(int(argv.size()), argv.data(), "C:/jsrf/bin", err);
    };
    const std::string log = (dir / "ticks.txt").string();
    std::optional<host::Options> o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--skip-draw-every", "2",
                                            "--tick-hash-log", log, "--tick-dump", "4000", "--dump-dir", dir.string()});
    REQUIRE_MESSAGE(o, err);
    CHECK(o->skip_draw_every == 2u);
    CHECK(o->tick_hash_log == log);
    CHECK(o->tick_dump == 4000u);
    CHECK(o->hybrid_only_options == std::vector<std::string>{"--skip-draw-every", "--tick-hash-log", "--tick-dump"});
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--skip-draw-every", "2"}));
    CHECK(err == "--skip-draw-every needs --deterministic");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--skip-draw-every", "1"}));
    CHECK(err == "--skip-draw-every needs a whole number from 2 to 1000");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--tick-hash-log", log}));
    CHECK(err == "--tick-hash-log needs --deterministic");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--tick-hash-log", log, "--hash-log", log}));
    CHECK(err == "--tick-hash-log must name a different file than --hash-log");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--tick-dump", "10"}));
    CHECK(err == "--dump-frame or --tick-dump and --dump-dir go together");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--tick-dump", "10", "--dump-frame", "3",
                       "--dump-dir", dir.string()}));
    CHECK(err == "--tick-dump and --dump-frame write to the same folder; give one");
}

// Spec M16-D12 (user ruling of 2026-10-17): --catch-up <n> is the most game ticks per shown frame, 1 (off) to 4. The
// platform default is 1 on a desktop host and 3 on the PS Vita; a deterministic run is always 1.
TEST_CASE("parse_cli: --catch-up takes 1 to 4 and defaults to off on a desktop") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->catch_up_ticks == 1u);
    }
    for (const char* value : {"1", "2", "3", "4"}) {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--catch-up";
        std::string v = value;
        char* argv[] = {a0, a1, a2, a3, v.data()};
        auto o = host::parse_cli(5, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->catch_up_ticks == uint32_t(value[0] - '0'));
        CHECK(o->hybrid_only_options.empty());   // both hosts take it
    }
    for (const char* value : {"0", "5", "-1", "2.5", "", "three", "03x"}) {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--catch-up";
        std::string v = value;
        char* argv[] = {a0, a1, a2, a3, v.data()};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err));
        CHECK(err.find("--catch-up needs a whole number from 1 to 4") != std::string::npos);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--catch-up";
        char* argv[] = {a0, a1, a2, a3};
        CHECK_FALSE(host::parse_cli(4, argv, exe, err));   // missing value
        CHECK(err.find("--catch-up needs a whole number from 1 to 4") != std::string::npos);
    }
}

TEST_CASE("parse_cli: --catch-up above 1 with --deterministic is a bad command line, 1 is not") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--deterministic", a4[] = "--catch-up", a5[] = "2";
        char* argv[] = {a0, a1, a2, a3, a4, a5};
        CHECK_FALSE(host::parse_cli(6, argv, exe, err));
        CHECK(err.find("--catch-up above 1 needs normal mode") != std::string::npos);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--catch-up", a4[] = "4", a5[] = "--deterministic";
        char* argv[] = {a0, a1, a2, a3, a4, a5};
        CHECK_FALSE(host::parse_cli(6, argv, exe, err));   // in either order
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--deterministic", a4[] = "--catch-up", a5[] = "1";
        char* argv[] = {a0, a1, a2, a3, a4, a5};
        auto o = host::parse_cli(6, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->catch_up_ticks == 1u);
    }
}

TEST_CASE("kUsage names --catch-up") {
    CHECK(std::string(host::kUsage).find("[--catch-up <1-4>]") != std::string::npos);
}

// ---- M17-D22: the gxm renderer's options (a PC build has no libgxm; the Vita's acceptance path is in
// test_cli_gxm_forced.cpp, which compiles with JSRF_RHI_GXM_AVAILABLE defined) ----

namespace {
std::optional<host::Options> parse_args(std::vector<std::string> args, std::string& err) {
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    return host::parse_cli(int(argv.size()), argv.data(), "C:/jsrf/bin", err);
}
}  // namespace

TEST_CASE("M17-D22: --renderer gxm is a bad command line on a PC build") {
#ifndef JSRF_RHI_GXM_AVAILABLE
    std::string err;
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, err));
    CHECK(err == "--renderer gxm is PS Vita only");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "vulkan"}, err));
    CHECK(err == "--renderer needs sdlgpu, gles2 or null");
#endif
}

TEST_CASE("M17-D22: every --gxm-* option needs --renderer gxm") {
    // The switches take no value, the levers take =on or =off (M17-D12 levers 1-4), --gxm-display-queue takes 3 or 4.
    const char* const flags[] = {"--gxm-strict-bank", "--gxm-gles2-compat", "--gxm-quantize-lod-bias=on",
                                 "--gxm-half-chains=off", "--gxm-drop-depth-store=on", "--gxm-alpha-one-targets=off",
                                 "--gxm-native-vertex-math=on"};
    for (const char* flag : flags) {
        const std::string name = std::string(flag).substr(0, std::string(flag).find('='));
        std::string err;
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", flag}, err));
        CHECK(err == name + " requires --renderer gxm");
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", flag}, err));
        CHECK(err == name + " requires --renderer gxm");
    }
    for (const char* option : {"--gxm-bank", "--gxm-miss-file"}) {
        std::string err;
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", option, "ux0:data/x"}, err));
        CHECK(err == std::string(option) + " requires --renderer gxm");
    }
    std::string err;
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-display-queue", "3"}, err));
    CHECK(err == "--gxm-display-queue requires --renderer gxm");
}

TEST_CASE("M17-D22: the four levers take =on or =off and nothing else") {
    for (const char* lever : {"--gxm-quantize-lod-bias", "--gxm-half-chains", "--gxm-drop-depth-store",
                              "--gxm-alpha-one-targets", "--gxm-native-vertex-math"}) {
        const std::string expected = std::string(lever) + " needs =on or =off";
        std::string err;
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", lever}, err));
        CHECK(err == expected);
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", std::string(lever) + "=maybe"}, err));
        CHECK(err == expected);
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", std::string(lever) + "="}, err));
        CHECK(err == expected);
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", std::string(lever) + "=ON"}, err));
        CHECK(err == expected);
        // A bare lever followed by the renderer must not take "--renderer" for a value.
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", lever, "--renderer", "gles2"}, err));
        CHECK(err == expected);
    }
    std::string err;
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-strict-bank=on"}, err));
    CHECK(err == "unknown option: --gxm-strict-bank=on");
}

TEST_CASE("M17-D22: --gxm-display-queue is 3 or 4 and --gxm-headroom-bytes a whole number, with any renderer") {
    std::string err;
    for (const char* bad : {"2", "5", "0", "three", "", "-3", "33"}) {
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-display-queue", bad}, err));
        CHECK(err == "--gxm-display-queue needs 3 or 4");
    }
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-display-queue"}, err));
    CHECK(err == "--gxm-display-queue needs 3 or 4");

    // Headroom is the only gxm option that needs no renderer (the Vita native host holds the block whatever draws).
    auto options = parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-headroom-bytes", "16777216"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_headroom_bytes == 16777216u);
    options = parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-headroom-bytes", "0"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_headroom_bytes == 0u);
    options = parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-headroom-bytes", "4294967296"}, err);   // over 32 bits
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_headroom_bytes == 4294967296ull);
    for (const char* bad : {"", "abc", "-1", "1.5", "0x10", "12 ", "18446744073709551616"}) {
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-headroom-bytes", bad}, err));
        CHECK(err == "--gxm-headroom-bytes needs a whole number of bytes");
    }
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-headroom-bytes"}, err));
    CHECK(err == "--gxm-headroom-bytes needs a whole number of bytes");
}

TEST_CASE("M17-D3: a headroom block larger than the build's biggest allocation is refused, not cut to its low bits") {
    // The Vita's size_t is 32 bits; the option is a 64-bit number. 4 GiB would have become a zero-byte block, and
    // 4 GiB + 4 KiB a 4 KiB one, while the log claimed the full size.
    constexpr uint64_t kVitaLargest = 0xFFFFFFFFull;
    size_t size = 12345;
    CHECK(host::headroom_block_size(8388608, kVitaLargest, size));
    CHECK(size == 8388608);
    CHECK(host::headroom_block_size(kVitaLargest, kVitaLargest, size));
    CHECK(size == size_t(kVitaLargest));
    size = 7;
    CHECK_FALSE(host::headroom_block_size(4294967296ull, kVitaLargest, size));
    CHECK_FALSE(host::headroom_block_size(4294971392ull, kVitaLargest, size));
    CHECK_FALSE(host::headroom_block_size(UINT64_MAX, kVitaLargest, size));
    CHECK(size == 7);   // untouched on a refusal
    // A 64-bit build takes whatever fits its size_t.
    CHECK(host::headroom_block_size(4294967296ull, SIZE_MAX, size) == (sizeof(size_t) == 8));
}

TEST_CASE("M17-D22: --cache-opaque-scan=on|off works with both renderers that run the certificate") {
    std::string err;
    auto options = parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--cache-opaque-scan=on"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->cache_opaque_scan);
    rhi::GpuOptions gpu;
    host::apply_gxm_options(*options, gpu);
    CHECK(gpu.cache_opaque_scan);
    options = parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--cache-opaque-scan=off"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK_FALSE(options->cache_opaque_scan);
    // The option may precede the renderer (an option file lists them in any order).
    options = parse_args({"jsrf", "--xbe", "d.xbe", "--cache-opaque-scan=on", "--renderer", "gles2"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->cache_opaque_scan);

    for (const char* bad : {"--cache-opaque-scan", "--cache-opaque-scan=1", "--cache-opaque-scan=", "--cache-opaque-scan=On"}) {
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", bad}, err));
        CHECK(err == "--cache-opaque-scan needs =on or =off");
    }
    // The SDL GPU and null renderers have no certificate to cache.
    for (const char* renderer : {"sdlgpu", "null"}) {
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", renderer, "--cache-opaque-scan=on"}, err));
        CHECK(err == "--cache-opaque-scan requires --renderer gles2 or gxm");
    }
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--cache-opaque-scan=on"}, err));   // the default is sdlgpu
    CHECK(err == "--cache-opaque-scan requires --renderer gles2 or gxm");
}

TEST_CASE("M17-D11: a deterministic run reaches the gxm renderer, where any bank miss is fatal") {
    std::string err;
    auto options = parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    rhi::GpuOptions gpu;
    CHECK_FALSE(gpu.gxm_deterministic);
    host::apply_gxm_options(*options, gpu);
    CHECK(gpu.gxm_deterministic);
    options = parse_args({"jsrf", "--xbe", "d.xbe"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    host::apply_gxm_options(*options, gpu);
    CHECK_FALSE(gpu.gxm_deterministic);
}

TEST_CASE("M17-D22: the gxm options default to off and the device paths") {
    std::string err;
    const auto options = parse_args({"jsrf", "--xbe", "d.xbe"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK_FALSE(options->gxm_strict_bank);
    CHECK_FALSE(options->gxm_gles2_compat);
    CHECK_FALSE(options->gxm_quantize_lod_bias);
    CHECK_FALSE(options->gxm_half_chains);
    CHECK_FALSE(options->gxm_drop_depth_store);
    CHECK_FALSE(options->gxm_alpha_one_targets);
    CHECK(options->gxm_bank_path == "ux0:data/jsrf/gxm-bank.bin");
    CHECK(options->gxm_miss_path == "ux0:data/jsrf/gxm-misses.txt");
    CHECK(options->gxm_identity_dir.empty());
    CHECK(options->gxm_headroom_bytes == 0u);
    CHECK_FALSE(options->cache_opaque_scan);
    CHECK(options->renderer == host::Renderer::SdlGpu);   // gles2 stays the default until M17-D17 passes
    // The GpuOptions defaults are the same strings, so a host that maps nothing still gets the documented paths.
    const rhi::GpuOptions gpu;
    CHECK(gpu.gxm_bank_path == options->gxm_bank_path);
    CHECK(gpu.gxm_miss_path == options->gxm_miss_path);
    CHECK_FALSE(gpu.gxm_strict_bank);
    CHECK_FALSE(gpu.gxm_gles2_compat);
    CHECK_FALSE(gpu.gxm_quantize_lod_bias);
    CHECK_FALSE(gpu.gxm_half_chains);
    CHECK_FALSE(gpu.gxm_drop_depth_store);
    CHECK_FALSE(gpu.gxm_alpha_one_targets);
    CHECK_FALSE(gpu.cache_opaque_scan);
    CHECK(gpu.gxm_display_queue == 3u);
    CHECK(options->gxm_display_queue == 3u);
}

TEST_CASE("M17-D22: --gxm-identities needs --renderer null and an existing folder") {
    std::string err;
    const std::string existing = std::filesystem::temp_directory_path().string();
    auto options = parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--gxm-identities", existing}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_identity_dir == std::filesystem::path(existing));
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--gxm-identities", existing}, err));
    CHECK(err == "--gxm-identities requires --renderer null");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-identities", existing}, err));
    CHECK(err == "--gxm-identities requires --renderer null");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--gxm-identities", "Z:/jsrf/no/such"}, err));
    CHECK(err == "--gxm-identities: folder does not exist");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--gxm-identities"}, err));
    CHECK(err == "--gxm-identities: folder does not exist");
}

TEST_CASE("M17 Task 22: --gxm-identities refuses a folder inside the repository and the census beside it") {
    std::string err;
    const std::string inside = std::filesystem::path(__FILE__).parent_path().string();   // this source file's folder
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--gxm-identities", inside}, err));
    CHECK(err == "--gxm-identities: the folder is inside the repository (it holds data derived from the game)");
    const std::string existing = std::filesystem::temp_directory_path().string();
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--gxm-identities", existing,
                            "--rhi-census", "census.json"}, err));
    CHECK(err == "--gxm-identities cannot be combined with --rhi-census (each is its own observer run)");
    CHECK(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--gxm-identities", existing}, err));
}

TEST_CASE("M17-D22: option files take the gxm flags without a value and the paths with one") {
    const test_support::TempDir temp_dir("gxm_options");
    const std::filesystem::path file = temp_dir.path() / "options.cfg";
    {
        std::ofstream out(file, std::ios::binary);
        out << "--gxm-strict-bank\n--gxm-bank ux0:data/other/bank.bin\n";
    }
    std::vector<std::string> args;
    std::string err;
    CHECK(host::read_option_file(file, args, err));
    CHECK(args == std::vector<std::string>{"--gxm-strict-bank", "--gxm-bank", "ux0:data/other/bank.bin"});
    {
        std::ofstream out(file, std::ios::binary);
        out << "--gxm-half-chains yes\n";
    }
    args.clear();
    CHECK_FALSE(host::read_option_file(file, args, err));
    CHECK(err.find("--gxm-half-chains takes no value") != std::string::npos);
}

TEST_CASE("kUsage names the gxm options") {
    const std::string usage = host::kUsage;
    CHECK(usage.find("--renderer gxm (PS Vita only)") != std::string::npos);
    CHECK(usage.find("--gxm-identities <folder> (requires --renderer null") != std::string::npos);
}

TEST_CASE("parse_cli: --rhi-census-windows lists inclusive frame ranges for the census (M17 S9)") {
    std::string err;
    const auto parse = [&](const char* windows, bool census = true) {
        std::vector<std::string> storage = {"jsrf", "--xbe", "default.xbe", "--renderer", "null"};
        if (census) { storage.push_back("--rhi-census"); storage.push_back("census.json"); }
        if (windows) { storage.push_back("--rhi-census-windows"); storage.push_back(windows); }
        std::vector<char*> args;
        for (auto& word : storage) args.push_back(word.data());
        return host::parse_cli(int(args.size()), args.data(), ".", err);
    };
    auto options = parse("121-1111,1171-1441,1531-1621,1681-2941");
    REQUIRE_MESSAGE(options, err);
    REQUIRE(options->rhi_census_windows.size() == 4);
    CHECK(options->rhi_census_windows[0] == std::make_pair(uint64_t(121), uint64_t(1111)));
    CHECK(options->rhi_census_windows[3] == std::make_pair(uint64_t(1681), uint64_t(2941)));
    options = parse("7-7");
    REQUIRE_MESSAGE(options, err);
    CHECK(options->rhi_census_windows.size() == 1);
    options = parse(nullptr);
    REQUIRE_MESSAGE(options, err);
    CHECK(options->rhi_census_windows.empty());
    // The windows describe a census, so they need one.
    CHECK_FALSE(parse("1-2", false));
    CHECK(err.find("requires --rhi-census") != std::string::npos);
    // A range runs forward from frame 1, and every item is whole numbers joined by one dash.
    for (const char* bad : {"5-3", "0-4", "a-b", "", "1-2,", ",1-2", "1-2-3", "12", "1-", "-2", "1 - 2", "1-+2"}) {
        CAPTURE(bad);
        CHECK_FALSE(parse(bad));
        CHECK(err.find("--rhi-census-windows") != std::string::npos);
    }
    CHECK_FALSE(parse(nullptr, true) == std::nullopt);   // the census alone stays valid
}

// ---- M17-D16 (amended 2026-10-18): the drop-free frame queue of a probe comparison ----

TEST_CASE("M17-D16: --keep-every-frame is off by default and needs --deterministic") {
    std::string err;
    auto options = parse_args({"jsrf", "--xbe", "d.xbe"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK_FALSE(options->keep_every_frame);
    options = parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--keep-every-frame"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->keep_every_frame);
    // Any renderer, and in either order with --deterministic.
    options = parse_args({"jsrf", "--xbe", "d.xbe", "--keep-every-frame", "--renderer", "gles2", "--deterministic"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->keep_every_frame);
    // Outside deterministic mode the game thread's waits for the render thread would change what the game sees.
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--keep-every-frame"}, err));
    CHECK(err == "--keep-every-frame needs --deterministic");
    // It is a flag: a value after it is a stray argument.
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--keep-every-frame", "on"}, err));
}

// ---- M17-D18, D22: the FrameList recording options ----

TEST_CASE("M17-D18: the frame recording options default to off") {
    std::string err;
    const auto options = parse_args({"jsrf", "--xbe", "d.xbe"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK_FALSE(options->record_frames.has_value());
    CHECK(options->record_dir.empty());
    CHECK(options->replay_dir.empty());
}

TEST_CASE("M17-D18: --record-frames and --record-dir go together, in a deterministic run, outside the repository") {
    std::string err;
    const std::string existing = std::filesystem::temp_directory_path().string();
    auto options = parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "5-9", "--record-dir", existing},
                              err);
    REQUIRE_MESSAGE(bool(options), err);
    REQUIRE(options->record_frames.has_value());
    CHECK(options->record_frames->first == 5);
    CHECK(options->record_frames->second == 9);
    CHECK(options->record_dir == std::filesystem::path(existing));
    // A single frame is a range of one; the order of the two options does not matter; any renderer takes them.
    options = parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--record-dir", existing, "--deterministic",
                          "--record-frames", "7-7"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->record_frames->first == 7);
    CHECK(options->record_frames->second == 7);
    CHECK(parse_args({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--deterministic", "--record-frames", "1-10000",
                      "--record-dir", existing}, err));

    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--record-frames", "5-9", "--record-dir", existing}, err));
    CHECK(err == "--record-frames needs --deterministic");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "5-9"}, err));
    CHECK(err == "--record-frames and --record-dir go together");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-dir", existing}, err));
    CHECK(err == "--record-frames and --record-dir go together");

    for (const char* bad : {"0-3", "9-5", "5", "5-", "-5", "a-b", "1-2,4-5", "", "5-9x"}) {
        CAPTURE(bad);
        CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", bad, "--record-dir", existing},
                               err));
        CHECK(err == "--record-frames needs one range <first>-<last> of frames from 1");
    }
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "1-10001", "--record-dir", existing},
                           err));
    CHECK(err == "--record-frames: at most 10000 frames can be recorded at once");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames"}, err));
    CHECK(err == "--record-frames needs one range <first>-<last> of frames from 1");

    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "5-9", "--record-dir",
                            "Z:/jsrf/no/such"}, err));
    CHECK(err == "--record-dir: folder does not exist");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "5-9", "--record-dir"}, err));
    CHECK(err == "--record-dir: folder does not exist");
    const std::string inside = std::filesystem::path(__FILE__).parent_path().string();   // this source file's folder
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "5-9", "--record-dir", inside},
                           err));
    CHECK(err == "--record-dir: the folder is inside the repository (frame recordings hold data from the game)");
}

TEST_CASE("M17-D18: --replay-dir needs no XBE, an existing folder outside the repository, and no recording beside it") {
    std::string err;
    const std::string existing = std::filesystem::temp_directory_path().string();
    auto options = parse_args({"jsrf", "--replay-dir", existing}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->replay_dir == std::filesystem::path(existing));
    CHECK(options->xbe.empty());
    // It takes the renderer, the probes and the probe folder like a game run does.
    options = parse_args({"jsrf", "--renderer", "gles2", "--probe-dir", existing, "--replay-dir", existing}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->renderer == host::Renderer::Gles2);

    CHECK_FALSE(parse_args({"jsrf", "--renderer", "null"}, err));   // without it, the XBE is still required
    CHECK(err == "--xbe is required");
    CHECK_FALSE(parse_args({"jsrf", "--replay-dir", "Z:/jsrf/no/such"}, err));
    CHECK(err == "--replay-dir: folder does not exist");
    CHECK_FALSE(parse_args({"jsrf", "--replay-dir"}, err));
    CHECK(err == "--replay-dir: folder does not exist");
    const std::string inside = std::filesystem::path(__FILE__).parent_path().string();
    CHECK_FALSE(parse_args({"jsrf", "--replay-dir", inside}, err));
    CHECK(err == "--replay-dir: the folder is inside the repository (frame recordings hold data from the game)");
    CHECK_FALSE(parse_args({"jsrf", "--deterministic", "--record-frames", "1-2", "--record-dir", existing, "--replay-dir",
                            existing}, err));
    CHECK(err == "--replay-dir cannot be combined with --record-frames");
}

TEST_CASE("M17-D16: --replay-draws and --replay-describe go with --replay-dir") {
    std::string err;
    const std::string existing = std::filesystem::temp_directory_path().string();
    auto options = parse_args({"jsrf", "--replay-dir", existing}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->replay_draws.empty());
    CHECK_FALSE(options->replay_describe);
    // Counts from 1, sorted and without repeats: each is one more replay of the recording, probed in order.
    options = parse_args({"jsrf", "--replay-dir", existing, "--replay-draws", "40,7,40,1", "--replay-describe"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->replay_draws == std::vector<uint32_t>{1, 7, 40});
    CHECK(options->replay_describe);
    for (const char* bad : {"0", "1,0", "a", "", "1,,2", "100000", "-3", "5,"}) {
        CAPTURE(bad);
        CHECK_FALSE(parse_args({"jsrf", "--replay-dir", existing, "--replay-draws", bad}, err));
        CHECK(err == "--replay-draws needs draw counts from 1 to 99999, separated by commas");
    }
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--replay-draws", "3"}, err));
    CHECK(err == "--replay-draws needs --replay-dir");
    CHECK_FALSE(parse_args({"jsrf", "--xbe", "d.xbe", "--replay-describe"}, err));
    CHECK(err == "--replay-describe needs --replay-dir");
}

TEST_CASE("M17-D18: the recording options are not hybrid-only: both hosts parse them") {
    std::string err;
    const std::string existing = std::filesystem::temp_directory_path().string();
    const auto options = parse_args({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "1-2", "--record-dir",
                                     existing, "--replay-dir", existing}, err);
    CHECK_FALSE(options);   // the pair is refused for being together, not for being the hybrid host's
    CHECK(err == "--replay-dir cannot be combined with --record-frames");
    const auto replay = parse_args({"jsrf", "--replay-dir", existing}, err);
    REQUIRE_MESSAGE(bool(replay), err);
    CHECK(replay->hybrid_only_options.empty());
}

TEST_CASE("M17-D18: the usage line names the recording options") {
    const std::string usage = host::kUsage;
    CHECK(usage.find("--record-frames <first>-<last> --record-dir <folder>") != std::string::npos);
    CHECK(usage.find("--replay-dir <folder>") != std::string::npos);
}
