#include <doctest/doctest.h>

#include "symbols/csv.h"

using namespace host::symbols;

TEST_CASE("parse_csv handles quotes, escaped quotes, CRLF and empty fields") {
    CsvTable t;
    std::string err;
    REQUIRE_MESSAGE(parse_csv("a,b,c\r\n1,\"x,y\",\r\n2,\"say \"\"hi\"\"\",z\n", t, err), err);
    REQUIRE(t.header == std::vector<std::string>{"a", "b", "c"});
    REQUIRE(t.rows.size() == 2);
    CHECK(t.rows[0] == std::vector<std::string>{"1", "x,y", ""});
    CHECK(t.rows[1] == std::vector<std::string>{"2", "say \"hi\"", "z"});
    CHECK(t.col("b") == 1);
    CHECK(t.col("nope") == -1);
}

TEST_CASE("parse_csv rejects ragged rows and unterminated quotes") {
    CsvTable t;
    std::string err;
    CHECK_FALSE(parse_csv("a,b\n1\n", t, err));
    CHECK(err.find("fields") != std::string::npos);
    CHECK_FALSE(parse_csv("a\n\"open\n", t, err));
}

TEST_CASE("number and hex helpers") {
    CHECK(parse_u32("0x0018E930") == 0x0018E930u);
    CHECK(parse_u32("187") == 187u);
    CHECK_FALSE(parse_u32("0x").has_value());
    CHECK_FALSE(parse_u32("12z").has_value());
    CHECK_FALSE(parse_u32("").has_value());
    std::vector<uint8_t> b;
    REQUIRE(parse_hex_bytes("64A1280000", b));
    CHECK(b == std::vector<uint8_t>{0x64, 0xA1, 0x28, 0x00, 0x00});
    CHECK_FALSE(parse_hex_bytes("6", b));
    CHECK_FALSE(parse_hex_bytes("G0", b));
    CHECK(hex8(0x18E930) == "0x0018E930");
}
