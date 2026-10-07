#include <doctest/doctest.h>

#include "symbols/csv.h"

using namespace host::symbols;

TEST_CASE("parse_csv handles quotes, escaped quotes, CRLF and empty fields") {
    CsvTable t;
    std::string err;
    // Row 1: a quoted field containing a comma, then an empty last field, with a CRLF line end.
    // Row 2: "" inside quotes is an escaped quote; the file ends in a bare LF.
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
    CHECK_FALSE(parse_csv("a,b\n1\n", t, err));  // row has 1 field, the header has 2
    CHECK(err.find("fields") != std::string::npos);
    CHECK_FALSE(parse_csv("a\n\"open\n", t, err));  // the quote is never closed
}

TEST_CASE("number and hex helpers") {
    CHECK(parse_u32("0x0018E930") == 0x0018E930u);
    CHECK(parse_u32("187") == 187u);
    CHECK_FALSE(parse_u32("0x").has_value());  // prefix with no digits
    CHECK_FALSE(parse_u32("12z").has_value());
    CHECK_FALSE(parse_u32("").has_value());
    std::vector<uint8_t> b;
    REQUIRE(parse_hex_bytes("64A1280000", b));  // 64 = FS prefix, A1 = mov eax, moffs32 (the start of fs:[0x28])
    CHECK(b == std::vector<uint8_t>{0x64, 0xA1, 0x28, 0x00, 0x00});
    CHECK_FALSE(parse_hex_bytes("6", b));  // odd number of digits
    CHECK_FALSE(parse_hex_bytes("G0", b));
    CHECK(hex8(0x18E930) == "0x0018E930");
}
