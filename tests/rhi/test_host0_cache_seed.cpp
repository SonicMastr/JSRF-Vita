#include "gles2/host0_cache_seed.h"
#include <doctest/doctest.h>
#include <map>
#include <stdexcept>

using namespace rhi::gles2;
namespace {
constexpr char kDriver[] = "qualified driver 2cf fixture";
constexpr char kIdentity[] = "exact vertex/fragment source and bindings";
constexpr char kSeed[] = "host0:jsrf-shader-seeds/2cf";
void check(bool ok, const char* reason) { if (!ok) throw std::runtime_error(reason); }
struct Fixture {
    std::string key = program_cache_key(kDriver, kIdentity);
    std::string primary = "ux0:data/jsrf/shaders/" + key + ".bin";
    std::string seed = std::string(kSeed) + "/" + key + ".bin";
    std::map<std::string, std::vector<uint8_t>> files;
    std::vector<std::string> reads;
    size_t greatest_limit = 0;
    bool load(std::vector<uint8_t>& binary, std::string& selected, const std::string& directory = kSeed,
              const std::string* key_override = nullptr) {
        std::vector<uint8_t> record;
        const bool found = read_cache_with_host0_seed(primary, key_override ? *key_override : key, directory,
            [&](const std::string& path, std::vector<uint8_t>& out, size_t maximum) {
                reads.push_back(path);
                greatest_limit = std::max(greatest_limit, maximum);
                const auto it = files.find(path);
                if (it == files.end() || it->second.empty() || it->second.size() > maximum) return false;
                out = it->second;
                return true;
            }, record, selected);
        return found && decode_program_cache(record, kDriver, kIdentity, binary);
    }
    std::vector<uint8_t> record(const std::string& driver = kDriver, const std::string& identity = kIdentity) {
        return encode_program_cache(driver, identity, {1, 2, 3, 4});
    }
};
void primary_priority() {
    Fixture f; f.files[f.primary] = f.record(); f.files[f.seed] = f.record();
    std::vector<uint8_t> binary; std::string path;
    check(f.load(binary, path), "primary hit lost");
    check(f.reads == std::vector<std::string>{f.primary} && path == f.primary, "seed read despite primary hit");
}
void seed_on_miss_is_read_only() {
    Fixture f; f.files[f.seed] = f.record(); const auto original = f.files;
    std::vector<uint8_t> binary; std::string path;
    check(f.load(binary, path) && binary == std::vector<uint8_t>({1, 2, 3, 4}), "qualified seed not reused on miss");
    check(f.reads == std::vector<std::string>({f.primary, f.seed}) && path == f.seed, "computed seed filename wrong");
    check(f.files == original, "seed files modified");
}
void disabled_or_missing_is_miss() {
    Fixture f; f.files[f.seed] = f.record(); std::vector<uint8_t> binary{9}; std::string path;
    check(!f.load(binary, path, "") && f.reads.size() == 1, "default-disabled seed read");
    f.files.clear(); f.reads.clear();
    check(!f.load(binary, path) && binary == std::vector<uint8_t>{9}, "missing cache changed output or hit");
}
void malformed_primary_keeps_rejection() {
    Fixture f; f.files[f.primary] = {1, 2, 3}; f.files[f.seed] = f.record();
    std::vector<uint8_t> binary{9}; std::string path;
    check(!f.load(binary, path) && binary == std::vector<uint8_t>{9}, "malformed primary reused");
    check(f.reads.size() == 1, "seed masked primary rejection");
}
void wrong_identity_or_driver_never_reused() {
    for (bool wrong_driver : {false, true}) {
        Fixture f; f.files[f.seed] = wrong_driver ? f.record("other driver") : f.record(kDriver, "other source");
        const auto original = f.files;
        std::vector<uint8_t> binary{9}; std::string path;
        check(!f.load(binary, path) && binary == std::vector<uint8_t>{9}, "wrong full identity accepted");
        check(f.files == original, "rejected seed modified");
    }
}
void payload_bounds_and_checksum() {
    Fixture f; f.files[f.seed].resize(kMaxProgramCacheBytes + 1, 0);
    std::vector<uint8_t> binary{9}; std::string path;
    check(!f.load(binary, path) && f.greatest_limit == kMaxProgramCacheBytes, "seed bound changed or oversized hit");
    f.files[f.seed] = f.record(); f.files[f.seed].back() ^= 1;
    check(!f.load(binary, path) && binary == std::vector<uint8_t>{9}, "damaged seed reused");
    f.files[f.seed] = {0};
    check(!f.load(binary, path), "malformed seed reused");
}
void paths_cannot_escape() {
    for (const std::string dir : {"ux0:elsewhere", "host0:../seeds", "host0:seeds//2cf", "host0:seeds/", "host0:"}) {
        Fixture f; std::vector<uint8_t> binary; std::string path;
        check(!f.load(binary, path, dir) && f.reads.size() == 1, "invalid seed root read");
    }
    Fixture f; std::vector<uint8_t> binary; std::string path; const std::string key = "../wrong.bin";
    check(!f.load(binary, path, kSeed, &key) && f.reads.size() == 1, "invalid key read");
}
}
TEST_CASE("host0 shader seed: ux0 priority") { CHECK_NOTHROW(primary_priority()); }
TEST_CASE("host0 shader seed: read-only seed on binary miss") { CHECK_NOTHROW(seed_on_miss_is_read_only()); }
TEST_CASE("host0 shader seed: disabled/missing is miss") { CHECK_NOTHROW(disabled_or_missing_is_miss()); }
TEST_CASE("host0 shader seed: malformed primary stays rejected") { CHECK_NOTHROW(malformed_primary_keeps_rejection()); }
TEST_CASE("host0 shader seed: wrong driver/source rejected") { CHECK_NOTHROW(wrong_identity_or_driver_never_reused()); }
TEST_CASE("host0 shader seed: payload bounds/checksum") { CHECK_NOTHROW(payload_bounds_and_checksum()); }
TEST_CASE("host0 shader seed: path/key cannot escape") { CHECK_NOTHROW(paths_cannot_escape()); }
