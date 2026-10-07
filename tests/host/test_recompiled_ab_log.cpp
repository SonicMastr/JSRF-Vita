#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "patch/recompiled_ab_log.h"

using host::patch::AbWriteLog;

namespace {

const uint8_t kOld[8] = {1, 2, 3, 4, 5, 6, 7, 8};

}  // namespace

TEST_CASE("AbWriteLog: a level gives back its writes and their old bytes, chunks of one write joined") {
    AbWriteLog log;
    CHECK(log.empty());
    log.begin(7);
    CHECK_FALSE(log.empty());
    log.append(0x1000, 4, kOld, true);
    log.append(0x1004, 2, kOld + 4, false);   // the next chunk of the same write
    log.append(0x2000, 1, kOld + 6, true);
    const AbWriteLog::Level level = log.end();
    CHECK(log.empty());
    CHECK_FALSE(level.given_up);
    REQUIRE(level.writes.size() == 2);
    CHECK(level.writes[0].address == 0x1000);
    CHECK(level.writes[0].size == 6);
    CHECK(level.writes[0].old_at == 0);
    CHECK(level.writes[1].address == 0x2000);
    CHECK(level.writes[1].size == 1);
    CHECK(level.writes[1].old_at == 6);
    CHECK(level.old_bytes == std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7});
}

TEST_CASE("AbWriteLog: the innermost level logs until it has called out") {
    AbWriteLog log;
    log.begin(3);
    CHECK(log.logging(3));
    CHECK_FALSE(log.logging(4));
}

TEST_CASE("AbWriteLog: a level that reaches either cap gives up and frees its log") {
    AbWriteLog by_writes(2, 100);
    by_writes.begin(0);
    by_writes.append(0x10, 1, kOld, true);
    CHECK(by_writes.logging(0));
    by_writes.append(0x20, 1, kOld, true);
    CHECK_FALSE(by_writes.logging(0));
    CHECK(by_writes.bytes_held() == 0);
    by_writes.append(0x30, 1, kOld, true);   // ignored
    by_writes.append(0x31, 1, kOld, false);
    const AbWriteLog::Level writes_level = by_writes.end();
    CHECK(writes_level.given_up);
    CHECK(writes_level.writes.empty());

    AbWriteLog by_bytes(100, 6);
    by_bytes.begin(0);
    by_bytes.append(0x10, 4, kOld, true);
    CHECK(by_bytes.logging(0));
    by_bytes.append(0x14, 2, kOld, false);
    CHECK_FALSE(by_bytes.logging(0));
    CHECK(by_bytes.bytes_held() == 0);
    CHECK(by_bytes.end().given_up);
}

TEST_CASE("AbWriteLog: an inner level that keeps its effects gives up the one around it, which then holds nothing") {
    // The game's main loop never returns: its level must not collect the logs of every call under it.
    AbWriteLog log;
    log.begin(0);
    log.append(0x100, 4, kOld, true);
    log.begin(0);
    log.append(0x200, 8, kOld, true);
    CHECK(log.bytes_held() > 0);
    log.end();
    log.keep_inner_effects();
    CHECK(log.bytes_held() == 0);
    CHECK_FALSE(log.logging(0));
    log.append(0x300, 4, kOld, true);   // ignored
    CHECK(log.bytes_held() == 0);
    const AbWriteLog::Level outer = log.end();
    CHECK(outer.given_up);
    CHECK(outer.writes.empty());
    CHECK(outer.old_bytes.empty());
    log.keep_inner_effects();   // the outermost: nothing around it
    CHECK(log.empty());
}
