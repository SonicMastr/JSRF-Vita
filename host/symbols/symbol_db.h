#pragma once
// Typed view of the committed symbols/*.csv exports (spec §12.1).
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace host::symbols {

struct FunctionSym {
    uint32_t address = 0, size = 0;
    std::string name, section, origin;
};

struct XdkSym {
    uint32_t address = 0;
    std::string name, library, callconv;
    bool redirect = false;
    std::vector<uint8_t> prologue;
};

struct FsAccess {
    uint32_t address = 0, length = 0;
    std::vector<uint8_t> bytes;
    int64_t fs_offset = -1;         // -1 for class "dynamic"
    uint32_t function_address = 0;  // 0 when not inside a function
    std::string function, cls;      // cls: "tib" | "kpcr" | "dynamic"
};

struct KernelImport {
    uint32_t slot = 0, thunk_address = 0, ordinal = 0;
    std::string name;
};

class SymbolDb {
public:
    // Loads functions.csv, xdk.csv, fs_accesses.csv and kernel_imports.csv from dir.
    bool load(const std::filesystem::path& dir, std::string& err);
    // Inserts a function, keeping functions() sorted by address.
    void add_function(FunctionSym f);
    // The function whose [address, address + size) contains addr, or nullptr.
    const FunctionSym* function_containing(uint32_t addr) const;
    // "name" at a function start, "name+0x41" inside one, otherwise "0x%08X".
    std::string describe(uint32_t addr) const;

    const std::vector<FunctionSym>& functions() const { return functions_; }
    const std::vector<XdkSym>& xdk() const { return xdk_; }
    const std::vector<FsAccess>& fs_accesses() const { return fs_; }
    const std::vector<KernelImport>& kernel_imports() const { return kernel_; }

private:
    std::vector<FunctionSym> functions_;
    std::vector<XdkSym> xdk_;
    std::vector<FsAccess> fs_;
    std::vector<KernelImport> kernel_;
};

}  // namespace host::symbols
