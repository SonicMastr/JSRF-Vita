#pragma once
// Typed view of the committed symbols/*.csv exports (spec §12.1).
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace host::symbols {

// One row of functions.csv. `origin` is "xdk", "crt" or "game"; `size` is in bytes.
struct FunctionSym {
    uint32_t address = 0, size = 0;
    std::string name, section, origin;
};

// One row of xdk.csv: an XDK/CRT function. `redirect` is true when the host must replace it (spec §12.1
// column notes). `prologue` is the original first instruction-aligned bytes (at least 5), which the patcher
// compares against the XBE before overwriting them with a JMP.
struct XdkSym {
    uint32_t address = 0;
    std::string name, library, callconv;
    bool redirect = false;
    std::vector<uint8_t> prologue;
};

// One row of fs_accesses.csv: an instruction with an FS segment prefix. `bytes` is the original
// instruction, checked before the site is rewritten.
struct FsAccess {
    uint32_t address = 0, length = 0;
    std::vector<uint8_t> bytes;
    int64_t fs_offset = -1;         // -1 for class "dynamic" (register-relative, so no fixed offset)
    uint32_t function_address = 0;  // 0 when not inside a function
    std::string function, cls;      // cls: "tib" | "kpcr" | "dynamic"
};

// One row of kernel_imports.csv: a slot of the XBE's kernel thunk table (spec §4: table at 0x001C3F60).
// `ordinal` is the xboxkrnl export number, i.e. the thunk entry with its 0x80000000 flag bit removed;
// `name` is the label Ghidra gave the slot (validate_symbols.py requires it to be non-empty).
struct KernelImport {
    uint32_t slot = 0, thunk_address = 0, ordinal = 0;
    std::string name;
};

// One row of game_patches.csv (hand-written, spec M4b-D6): a game-code site deterministic mode replaces with a JMP.
// `bytes` are the original leading bytes (at least 5), checked before the JMP is written.
struct GamePatchSym {
    uint32_t address = 0;
    std::string name;
    std::vector<uint8_t> bytes;
    std::string reason;
};

class SymbolDb {
public:
    // Loads functions.csv, xdk.csv, fs_accesses.csv and kernel_imports.csv from dir, and game_patches.csv if it exists.
    // (header_refs.csv and xdk_coverage.md are only used by the validator and humans.)
    bool load(const std::filesystem::path& dir, std::string& err);
    // Inserts a function, keeping functions() sorted by address.
    void add_function(FunctionSym f);
    // The latest-starting function whose [address, address + size) covers addr, or nullptr. Extents can
    // nest or overlap (7 cases in the real data), and only the latest-starting candidate is checked, so an
    // address in the tail of an outer function, past the end of an inner one, returns nullptr.
    const FunctionSym* function_containing(uint32_t addr) const;
    // "name" at a function start, "name+0x41" inside one, otherwise "0x%08X".
    std::string describe(uint32_t addr) const;

    const std::vector<FunctionSym>& functions() const { return functions_; }
    const std::vector<XdkSym>& xdk() const { return xdk_; }
    const std::vector<FsAccess>& fs_accesses() const { return fs_; }
    const std::vector<KernelImport>& kernel_imports() const { return kernel_; }
    const std::vector<GamePatchSym>& game_patches() const { return game_patches_; }

private:
    std::vector<FunctionSym> functions_;
    std::vector<XdkSym> xdk_;
    std::vector<FsAccess> fs_;
    std::vector<KernelImport> kernel_;
    std::vector<GamePatchSym> game_patches_;
};

}  // namespace host::symbols
