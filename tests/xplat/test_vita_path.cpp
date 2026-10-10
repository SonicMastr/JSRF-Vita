// How xplat paths become PS Vita paths (spec M13 §3, M15; libs/xplat/src/common/vita_path.h). The Vita's file calls
// take only '/' and have no current folder, so relative paths are put under the game's folder, ux0:data/jsrf/.
#include <doctest/doctest.h>

#include "common/vita_path.h"

TEST_CASE("Vita file identity recognizes device-rooted aliases without realpath") {
    CHECK(xplat::vita_path_identity("hashes.txt") == "ux0:/data/jsrf/hashes.txt");
    CHECK(xplat::vita_path_identity("UX0:data/jsrf/./folder/../HASHES.txt") ==
          xplat::vita_path_identity("ux0:/data/jsrf/hashes.txt"));
    CHECK(xplat::vita_path_identity("ux0:/../../hashes.txt") == "ux0:/hashes.txt");
    CHECK(xplat::vita_path_identity("app0:/hashes.txt") != xplat::vita_path_identity("hashes.txt"));
    CHECK(xplat::vita_path_identity("ux0:data/jsrf/hashes.txt") != xplat::vita_path_identity("other.txt"));
}

TEST_CASE("a relative path goes under ux0:data/jsrf/, with forward slashes") {
    CHECK(xplat::vita_path("Media\\Title\\TitleE.dat") == "ux0:data/jsrf/Media/Title/TitleE.dat");
    CHECK(xplat::vita_path("userdata/hdd") == "ux0:data/jsrf/userdata/hdd");
    CHECK(xplat::vita_path("") == "ux0:data/jsrf/");
}

TEST_CASE("a path from the root of the game's folder goes there too") {
    CHECK(xplat::vita_path("/Media/x.bin") == "ux0:data/jsrf/Media/x.bin");
    CHECK(xplat::vita_path("\\Media\\x.bin") == "ux0:data/jsrf/Media/x.bin");
}

TEST_CASE("a path with a Vita device is kept, with forward slashes") {
    CHECK(xplat::vita_path("ux0:data/jsrf/default.xbe") == "ux0:data/jsrf/default.xbe");
    CHECK(xplat::vita_path("app0:sce_sys\\icon0.png") == "app0:sce_sys/icon0.png");
    CHECK(xplat::vita_path("uma0:/jsrf") == "uma0:/jsrf");
}

TEST_CASE("mapping is idempotent, so a path that was mapped once can be passed again") {
    const std::string once = xplat::vita_path("Media\\Stage\\Stg00_.bin");
    CHECK(xplat::vita_path(once) == once);
}
