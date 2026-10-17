#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>

#include <xkrnl/exports.h>
#include "symbols/symbol_db.h"
#include "../support/temp_path.h"

using namespace host::symbols;
namespace fs = std::filesystem;

static void write(const fs::path& p, const std::string& text) {
    std::ofstream(p, std::ios::binary) << text;
}

TEST_CASE("SymbolDb loads every symbols file and answers address queries") {
    const test_support::TempDir temp_dir("symdb");
    const fs::path dir = temp_dir.path();
    write(dir / "functions.csv",
          "address,size,name,section,origin\n"
          "0x00011000,16,FUN_00011000,.text,game\n"
          "0x00148023,90,xapi__FUN_00148023,.text,xdk\n");
    write(dir / "xdk.csv",
          "address,name,library,callconv,redirect,prologue\n"
          // Prologues are synthetic 5-byte sequences: A1 <abs32> = mov eax, [moffs32]; and
          // 55 8B EC 83 EC = push ebp; mov ebp, esp; sub esp, ... (the imm8 byte is left out).
          "0x00148023,xapi__FUN_00148023,XAPILIB,unknown,no,A13C0C1E00\n"
          "0x00198F10,D3DDevice_Swap,D3D8,stdcall,yes,558BEC83EC\n");
    // Row 1 is the real CRT site 0x17E40E: mov eax, fs:[0x28] (64 A1 + disp32), class kpcr, quoted
    // disassembly containing a comma. Row 2 is register-relative: 64 8B 0C 85 00 00 00 00 =
    // mov ecx, fs:[eax*4] (modrm 0C + SIB 85 = [eax*4 + disp32]), so there is no fixed offset: class "dynamic".
    // (The empty function columns are just how this row was written.)
    write(dir / "fs_accesses.csv",
          "address,length,bytes,disasm,fs_offset,function_address,function,class\n"
          "0x0017E40E,6,64A128000000,\"MOV EAX,FS:[0x28]\",0x00000028,0x0017E3F8,FUN_0017E3F8,kpcr\n"
          "0x0017F000,8,648B0C8500000000,\"MOV ECX,FS:[EAX*4]\",,,,dynamic\n");
    write(dir / "kernel_imports.csv",
          "slot,thunk_address,ordinal,name\n"
          "0,0x001C3F60,187,NtClose\n");

    SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(dir, err), err);
    REQUIRE(db.functions().size() == 2);
    REQUIRE(db.xdk().size() == 2);
    CHECK(db.xdk()[1].redirect);
    CHECK(db.xdk()[1].prologue == std::vector<uint8_t>{0x55, 0x8B, 0xEC, 0x83, 0xEC});
    REQUIRE(db.fs_accesses().size() == 2);
    CHECK(db.fs_accesses()[0].fs_offset == 0x28);
    CHECK(db.fs_accesses()[0].function_address == 0x0017E3F8);
    CHECK(db.fs_accesses()[0].cls == "kpcr");
    CHECK(db.fs_accesses()[1].fs_offset == -1);
    CHECK(db.fs_accesses()[1].function_address == 0);
    REQUIRE(db.kernel_imports().size() == 1);
    CHECK(db.kernel_imports()[0].ordinal == 187);

    // xapi__FUN_00148023 covers [0x148023, 0x14807D): 90 bytes = 0x5A.
    CHECK(db.function_containing(0x00148023)->name == "xapi__FUN_00148023");
    CHECK(db.function_containing(0x00148064)->name == "xapi__FUN_00148023");
    CHECK(db.function_containing(0x0014807D) == nullptr);   // one past the end (0x148023 + 90)
    CHECK(db.function_containing(0x00010000) == nullptr);
    CHECK(db.describe(0x00148064) == "xapi__FUN_00148023+0x41");  // 0x148064 - 0x148023 = 0x41
    CHECK(db.describe(0x00011000) == "FUN_00011000");
    CHECK(db.describe(0x00200000) == "0x00200000");
}

TEST_CASE("SymbolDb::load reports a missing file") {
    SymbolDb db;
    std::string err;
    const test_support::TempDir temp_dir("symdb_missing");
    // A folder inside a fresh TempDir that is never created.
    CHECK_FALSE(db.load(temp_dir.path() / "no_such_dir", err));
    CHECK(err.find("functions.csv") != std::string::npos);
}

TEST_CASE("SymbolDb::load rejects an unknown fs: access class") {
    const test_support::TempDir temp_dir("symdb_badclass");
    const fs::path dir = temp_dir.path();
    write(dir / "functions.csv", "address,size,name,section,origin\n");
    write(dir / "xdk.csv", "address,name,library,callconv,redirect,prologue\n");
    write(dir / "kernel_imports.csv", "slot,thunk_address,ordinal,name\n");
    // 64 A1 28 00 00 00 = mov eax, fs:[0x28]; "kmpcr" is a typo of "kpcr" that apply_fs_rewrites would
    // otherwise treat as kpcr by default.
    const std::string header = "address,length,bytes,disasm,fs_offset,function_address,function,class\n";
    const std::string row_prefix = "0x0017E40E,6,64A128000000,x,0x00000028,0x0017E3F8,FUN_0017E3F8,";
    write(dir / "fs_accesses.csv", header + row_prefix + "kmpcr\n");
    SymbolDb db;
    std::string err;
    CHECK_FALSE(db.load(dir, err));
    CHECK(err.find("0x0017E40E") != std::string::npos);
    CHECK(err.find("kmpcr") != std::string::npos);

    // The three real classes load fine.
    for (const char* cls : {"tib", "kpcr", "dynamic"}) {
        write(dir / "fs_accesses.csv", header + row_prefix + cls + "\n");
        CHECK_MESSAGE(db.load(dir, err), cls, ": ", err);
    }
}

TEST_CASE("committed symbols/kernel_imports.csv agrees with the xkrnl export table") {
    SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(fs::path(JSRF_SOURCE_DIR) / "symbols", err), err);
    REQUIRE(db.kernel_imports().size() == xkrnl::kernel_exports().size);
    for (const KernelImport& k : db.kernel_imports()) {
        const xkrnl::KernelExport* e = xkrnl::find_kernel_export(k.ordinal);
        REQUIRE_MESSAGE(e, "ordinal ", k.ordinal, " missing from xkrnl table");
        if (!k.name.empty()) CHECK(k.name == e->name);
    }
}

TEST_CASE("the symbols folder's game_patches.csv rows load with their bytes (spec M4b-D6)") {
    host::symbols::SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(std::filesystem::path(JSRF_SOURCE_DIR) / "symbols", err), err);
    REQUIRE(db.game_patches().size() == 5);
    const host::symbols::GamePatchSym& lock = db.game_patches()[0];
    CHECK(lock.address == 0x0013B0A0);
    CHECK(lock.name == "cri_lock");
    CHECK(lock.bytes == std::vector<uint8_t>{0xA1, 0xA0, 0xEF, 0x25, 0x00, 0x85, 0xC0, 0x75, 0x2A, 0x56, 0x6A, 0xFE});
    CHECK(db.game_patches()[3].name == "vblank_counter_read");
    // Spec M16-D12: the game's RDTSC, then its alignment padding up to 0x0015FA30.
    const host::symbols::GamePatchSym& draw_tick = db.game_patches()[4];
    CHECK(draw_tick.address == 0x0015FA20);
    CHECK(draw_tick.name == "draw_tick");
    CHECK(draw_tick.bytes == std::vector<uint8_t>{0x0F, 0x31, 0xC3, 0xEB, 0x0B, 0x8D, 0xA4, 0x24, 0x00, 0x00, 0x00, 0x00,
                                                  0x8D, 0x64, 0x24, 0x00});
}
