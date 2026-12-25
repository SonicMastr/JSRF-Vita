// A shader's source as lines and words (gxm/source_text.h).
#include <string>
#include <vector>

#include "doctest.h"
#include "source_text.h"

using jet2::gxm::is;
using jet2::gxm::SourceLines;
using jet2::gxm::starts;

TEST_CASE("source text: the lines without comments and blanks") {
    const std::string text =
        "V2P main(VIn i) {\n\tfloat4 v0 = i.a0;   // the position\n\n// a line of its own\n  o.t0 = t;\r\n}";
    const SourceLines lines(text);
    const std::vector<std::string_view> wanted = {"V2P main(VIn i) {", "float4 v0 = i.a0;", "o.t0 = t;", "}"};
    CHECK(std::vector<std::string_view>(lines.begin(), lines.end()) == wanted);
    CHECK(lines.find(0, "o.t0 = t;") == 2);
    CHECK(lines.find(3, "o.t0 = t;") == lines.size());
    CHECK(SourceLines("").size() == 0);
    CHECK(SourceLines("\n \n//\n").size() == 0);
}

TEST_CASE("source text: what an input register is made of") {
    const SourceLines lines(
        "float4 v1 = i.a1;\nfloat4 v12 = defaults[12];\nfloat4 v3 =i.a3;\nfloat4 v1 = i.a7;\nfloat4 v4 = i.a4\n");
    CHECK(lines.input("v1") == "i.a1");   // the first
    CHECK(lines.input("v12") == "defaults[12]");
    CHECK(lines.input("v3").empty());     // written another way
    CHECK(lines.input("v4").empty());
    CHECK(lines.input("v2").empty());
    CHECK(lines.input("r1").empty());
    CHECK(lines.input("v").empty());
}

TEST_CASE("source text: words") {
    CHECK(is("float4", "float4"));
    CHECK_FALSE(is("float", "float4"));
    CHECK_FALSE(is("", "f"));
    CHECK(starts("float4 A = (v0.xyzw)", "float4 A = "));
    CHECK_FALSE(starts("float4", "float4 A = "));
}
