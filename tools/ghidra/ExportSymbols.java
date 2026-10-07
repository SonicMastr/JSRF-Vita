// Exports the symbol data the JSRF host needs from the current program (default.xbe).
// Usage: one script argument = output directory (spaces allowed; all args are joined),
// or no arguments to be prompted. Output is deterministic: address order, LF, UTF-8.
// Spec: docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md §12.1
//
// Reads, from the output directory, the hand-written redirect_overrides.csv and library_overrides.csv.
// Writes, into the output directory:
//   functions.csv       every function: address, size, name, section, origin (xdk | crt | game)
//   kernel_imports.csv  the decoded kernel thunk table (slot, address, ordinal, name)
//   fs_accesses.csv     every instruction with an FS prefix, classified tib | kpcr | dynamic
//   header_refs.csv     references into the XBE header page from code that is not replaced
//   xdk.csv             the XDK/CRT functions, with the redirect decision and patch prologue bytes
//   xdk_coverage.md     a human-readable audit of what is named, unnamed or suspicious
//   calls.csv           every call, tail jump, computed call, code pointer in data and code address in an operand
//   discovered_functions.csv  functions Ghidra never defined, found from those references (spec M12-D2)
// The host (host/symbols/symbol_db.cpp) and tools/validate_symbols.py consume these files.
// Everything is written in ascending address order so a re-run is byte-identical (spec §12.1 acceptance).
// @category JSRF
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressIterator;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.lang.OperandType;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.ExternalReference;
import ghidra.program.model.symbol.FlowType;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceManager;
import ghidra.program.model.symbol.Symbol;
import java.io.File;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;

public class ExportSymbols extends GhidraScript {
    // XBE sections that hold only XDK library code (spec §4): D3D8, DSOUND, XGRAPHC and XPP (XAPI peripherals).
    // A function in one of these sections belongs to that library whatever it is called.
    static final Set<String> XDK_SECTIONS = Set.of("D3D", "DSOUND", "XGRPH", "XPP");
    // The XBE header stores the kernel thunk table address XOR-ed with a key (spec §4). Same constants as
    // host/xbe/xbe.h. Retail is tried first; the debug key is the fallback for dev-kit XBEs.
    static final long THUNK_KEY_RETAIL = 0x5B6D40B6L;
    static final long THUNK_KEY_DEBUG = 0xEFB1F152L;

    private File outDir;
    /** library_overrides.csv: address -> library, read once before any export (see libraryOf(Function)). */
    private Map<Long, String> libraryOverrides = new HashMap<>();

    /** {instructionAddress, functionAddressOr0} of every class=dynamic fs: site (read by the coverage report). */
    final List<long[]> dynamicFsSites = new ArrayList<>();
    /** header_refs.csv rows whose ref_type is READ or WRITE (read by the coverage report). */
    final List<String> headerReadWriteRows = new ArrayList<>();

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        outDir = args.length > 0 ? new File(String.join(" ", args))
                                 : askDirectory("JSRF symbols output directory", "Export");
        outDir.mkdirs();
        libraryOverrides = loadLibraryOverrides();
        exportFunctions();
        exportKernelImports();
        exportFsAccesses();
        exportHeaderRefs();
        Set<Long> redirected = exportXdk();
        exportCoverage(redirected);
        exportCallGraph();
        println("JSRF symbols exported to " + outDir);
    }

    // ---- classification (spec §12.1, xdk.csv column notes) ----------------

    /**
     * True for names Ghidra generates for unnamed code (the game's own code has no symbols). Such a name
     * carries no library information, so outside the XDK sections these functions count as "game"
     * (spec §12.1); inside an XDK section libraryOf() has already decided the library from the section.
     */
    static boolean isGeneratedName(String n) {
        return n.startsWith("FUN_") || n.startsWith("thunk_FUN_") || n.startsWith("caseD_")
                || n.startsWith("switchD_") || n.startsWith("LAB_") || n.equals("default");
    }

    /** Library a function belongs to, or null for game code. */
    static String libraryOf(String name, String section) {
        // Ghidra's Function ID analyzer matches code against a library-signature database. When several
        // library functions share the same hash it cannot pick one and names the function
        // "FID_conflict:<one candidate>". The candidate is still a library name (e.g. a CRT "__ld12tod"),
        // so strip the marker before applying the prefix rules below (spec §12.1, xdk.csv column notes);
        // otherwise the "anything else named -> XAPILIB" fallback would misfile CRT functions.
        if (name.startsWith("FID_conflict:")) name = name.substring("FID_conflict:".length());
        // Decided by section first (spec §12.1), so unnamed helpers inside an XDK section still get the
        // right library; only .text and the other sections fall through to name prefixes.
        if (section.equals("D3D")) return "D3D8";
        if (section.equals("DSOUND")) return "DSOUND";
        if (section.equals("XGRPH")) return "XGRAPHC";
        if (section.equals("XPP")) return "XAPILIB";
        if (isGeneratedName(name)) return null;
        // Name prefixes for XDK code in .text (spec §12.1). "d3d__", "dsound__", "xgraph__" and "crt__" are
        // the prefixes WE add when naming a function by library without knowing its real name (AGENTS.md).
        if (name.startsWith("D3D") || name.startsWith("CDevice") || name.startsWith("CMiniport")
                || name.startsWith("d3d__")) return "D3D8";
        if (name.startsWith("DirectSound") || name.startsWith("CDirectSound") || name.startsWith("IDirectSound")
                || name.startsWith("CMcpx") || name.startsWith("DSound") || name.startsWith("XAudio")
                || name.startsWith("dsound__")) return "DSOUND";
        // "XGet..." is XAPI (e.g. XGetDevices), not XGRAPHC, hence the exclusion.
        if ((name.startsWith("XG") && !name.startsWith("XGet")) || name.startsWith("xgraph__")) return "XGRAPHC";
        // CRT names are C symbols with a leading underscore or MSVC-mangled C++ names starting with "?".
        if (name.startsWith("_") || name.startsWith("?") || name.startsWith("crt__")) return "CRT";
        // Any other real name is assumed to be XAPILIB. Known limit (spec §12.1): once game functions get
        // real names this fallback would misfile them; revisit before game renaming starts.
        return "XAPILIB";
    }

    String sectionOf(Address a) {
        MemoryBlock b = currentProgram.getMemory().getBlock(a);
        return b == null ? "" : b.getName();
    }

    /**
     * Library of a function: the hand-written override when there is one (library_overrides.csv, spec M11-D5),
     * otherwise the section and name rules. Every use goes through here, so an override reaches functions.csv's
     * origin, xdk.csv and the redirect rule's view of its callers alike.
     */
    String libraryOf(Function f) {
        String override = libraryOverrides.get(f.getEntryPoint().getOffset());
        if (override != null) return override;
        return libraryOf(f.getName(), sectionOf(f.getEntryPoint()));
    }

    /**
     * Reads the hand-maintained library_overrides.csv (address,library,reason) from the output directory:
     * address -> library (CRT, XAPILIB, XGRAPHC, D3D8 or DSOUND). It names the library of functions Ghidra left
     * unnamed in the CRT's address ranges, from the survey docs/superpowers/notes/2026-10-06-m11-crt-survey.md
     * (spec M11-D5), without renaming them in the Ghidra project. The reason column may contain commas, hence
     * the split limit of 3.
     */
    Map<Long, String> loadLibraryOverrides() throws Exception {
        Map<Long, String> m = new HashMap<>();
        File f = new File(outDir, "library_overrides.csv");
        if (!f.exists()) return m;
        List<String> lines = Files.readAllLines(f.toPath(), StandardCharsets.UTF_8);
        for (int i = 1; i < lines.size(); i++) {
            String line = lines.get(i).trim();
            if (line.isEmpty()) continue;
            String[] p = line.split(",", 3);
            m.put(Long.decode(p[0]), p[1]);
        }
        return m;
    }

    /** functions.csv origin column: game code has no library; CRT is "crt"; the other libraries are "xdk". */
    static String originOf(String library) {
        if (library == null) return "game";
        return library.equals("CRT") ? "crt" : "xdk";
    }

    /** Bytes from the entry point to the last byte of the function body. */
    static long sizeOf(Function f) {
        return f.getBody().getMaxAddress().subtract(f.getEntryPoint()) + 1;
    }

    // ---- output helpers ---------------------------------------------------

    /**
     * CSV-quotes a field only when it contains a comma, a double quote or a newline (quotes doubled).
     * This is the rule the host's parser (host/symbols/csv.cpp) and validate_symbols.py read; disassembly
     * text such as "MOV EAX,FS:[0x28]" contains a comma and so comes out quoted.
     */
    static String q(String s) {
        if (s.contains(",") || s.contains("\"") || s.contains("\n")) {
            return "\"" + s.replace("\"", "\"\"") + "\"";
        }
        return s;
    }

    static String hex8(long v) {
        return String.format("0x%08X", v);
    }

    /** Writes UTF-8 with LF line ends regardless of platform (spec §12.1: LF, byte-identical across exports). */
    void writeCsv(String file, String header, List<String> rows) throws Exception {
        try (Writer w = Files.newBufferedWriter(new File(outDir, file).toPath(), StandardCharsets.UTF_8)) {
            w.write(header);
            w.write("\n");
            for (String r : rows) {
                w.write(r);
                w.write("\n");
            }
        }
    }

    // ---- functions.csv ----------------------------------------------------

    void exportFunctions() throws Exception {
        List<String> rows = new ArrayList<>();
        // getFunctions(true) iterates in ascending address order, which keeps the output sorted.
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            // External functions are Ghidra's placeholders for imported symbols (the kernel exports). They
            // are not located in the XBE image, so they have no address or size to export.
            if (f.isExternal()) continue;
            String section = sectionOf(f.getEntryPoint());
            rows.add(String.join(",", hex8(f.getEntryPoint().getOffset()), Long.toString(sizeOf(f)),
                    q(f.getName()), section, originOf(libraryOf(f))));
        }
        writeCsv("functions.csv", "address,size,name,section,origin", rows);
    }

    // ---- kernel_imports.csv -----------------------------------------------

    /**
     * Address of the kernel thunk table. XBE header offset 0x158 holds it XOR-ed with a key (spec §4: the
     * game's table is at 0x001C3F60). If the retail decode does not land in mapped memory, the XBE was
     * linked with the debug key.
     */
    long thunkTableAddress() throws Exception {
        Memory mem = currentProgram.getMemory();
        long base = currentProgram.getImageBase().getOffset();
        long enc = mem.getInt(toAddr(base + 0x158)) & 0xFFFFFFFFL;
        long retail = enc ^ THUNK_KEY_RETAIL;
        if (mem.getBlock(toAddr(retail)) != null) return retail;
        return enc ^ THUNK_KEY_DEBUG;
    }

    /**
     * Name of the kernel export a thunk slot imports. Preferred source: the external reference that
     * Ghidra's XBE loader attaches to the slot (its label is the export name). Fallback: the slot's own
     * label, minus Ghidra's "PTR_" data prefix; an auto-generated "DAT_" label carries no name at all.
     */
    String kernelImportName(Address slot) {
        for (Reference r : getReferencesFrom(slot)) {
            if (r instanceof ExternalReference) {
                return ((ExternalReference) r).getExternalLocation().getLabel();
            }
        }
        Symbol s = getSymbolAt(slot);
        if (s == null) return "";
        String n = s.getName();
        if (n.startsWith("PTR_")) return n.substring(4);
        return n.startsWith("DAT_") ? "" : n;
    }

    void exportKernelImports() throws Exception {
        Memory mem = currentProgram.getMemory();
        long thunk = thunkTableAddress();
        List<String> rows = new ArrayList<>();
        // The table is an array of 32-bit entries ended by a zero entry (120 imports for this game, spec §4).
        // 1024 is only a safety bound against a damaged table.
        for (int slot = 0; slot < 1024; slot++) {
            Address a = toAddr(thunk + 4L * slot);
            long v = mem.getInt(a) & 0xFFFFFFFFL;
            if (v == 0) break;
            // Each entry is 0x80000000 | ordinal on disk (high bit = "import by ordinal"); the host replaces
            // it with a pointer at boot. Mask the flag off to get the ordinal.
            rows.add(String.join(",", Integer.toString(slot), hex8(a.getOffset()),
                    Long.toString(v & 0x7FFFFFFFL), q(kernelImportName(a))));
        }
        writeCsv("kernel_imports.csv", "slot,thunk_address,ordinal,name", rows);
    }

    // ---- fs_accesses.csv --------------------------------------------------

    /**
     * True for x86 legacy prefix bytes: segment overrides ES 26, CS 2E, SS 36, DS 3E, FS 64, GS 65;
     * operand-size 66; address-size 67; LOCK F0; REPNE F2; REP F3.
     */
    static boolean isPrefix(int x) {
        return x == 0x26 || x == 0x2E || x == 0x36 || x == 0x3E || x == 0x64 || x == 0x65
                || x == 0x66 || x == 0x67 || x == 0xF0 || x == 0xF2 || x == 0xF3;
    }

    /** Little-endian 32-bit value at b[i], or -1 if fewer than four bytes remain. */
    static long le32(byte[] b, int i) {
        if (i + 4 > b.length) return -1;
        return (b[i] & 0xFFL) | (b[i + 1] & 0xFFL) << 8 | (b[i + 2] & 0xFFL) << 16 | (b[i + 3] & 0xFFL) << 24;
    }

    static String hexBytes(byte[] b) {
        StringBuilder sb = new StringBuilder();
        for (byte x : b) sb.append(String.format("%02X", x & 0xFF));
        return sb.toString();
    }

    /**
     * For an instruction with an FS segment prefix, returns {disp32} for an absolute fs:[disp32] operand
     * or {-1} for register-relative addressing. Returns null when there is no FS prefix.
     *
     * Only the operand's addressing form is decoded, which is all the host needs (spec §6.2 step 5):
     * after the prefixes comes the opcode (0F introduces a two-byte opcode), then either a bare 32-bit
     * address (opcodes A0-A3, the "mov accumulator, moffs" forms) or a modrm byte. Modrm layout is
     * mod(2 bits) | reg(3) | rm(3); mod=00 with rm=101 means "absolute [disp32]", and every other mod/rm
     * combination is register-relative (possibly with a SIB byte). The code assumes a modrm byte follows
     * any other opcode; if one does not, the site is wrongly reported "dynamic", which is the safe side
     * because the host refuses to start when a dynamic site is not in a redirected function.
     */
    static long[] decodeFs(byte[] b) {
        int i = 0;
        boolean fs = false;
        while (i < b.length && isPrefix(b[i] & 0xFF)) {
            if ((b[i] & 0xFF) == 0x64) fs = true;
            i++;
        }
        if (!fs || i >= b.length) return null;
        int op = b[i++] & 0xFF;
        if (op == 0x0F) {
            if (i >= b.length) return null;
            op = 0x0F00 | (b[i++] & 0xFF);
        }
        // A0 mov al, moffs8 / A1 mov eax, moffs32 / A2 mov moffs8, al / A3 mov moffs32, eax.
        if (op >= 0xA0 && op <= 0xA3) return new long[] { le32(b, i) };   // moffs32 forms
        if (i >= b.length) return null;
        int modrm = b[i] & 0xFF;
        if ((modrm >> 6) == 0 && (modrm & 7) == 5) return new long[] { le32(b, i + 1) };
        return new long[] { -1 };
    }

    void exportFsAccesses() throws Exception {
        List<String> rows = new ArrayList<>();
        for (Instruction ins : currentProgram.getListing().getInstructions(true)) {
            byte[] b = ins.getBytes();
            long[] fs = decodeFs(b);
            if (fs == null) continue;
            long disp = fs[0];
            // tib:     fs:[0] is the SEH exception-list head. It sits at offset 0 in both the Xbox KPCR and
            //          the Windows TEB (NT_TIB.ExceptionList), so it runs natively (spec §4, ~1000 sites).
            // kpcr:    any other fixed offset (e.g. 0x24 Irql, 0x28 CurrentThread, 0x04 StackBase) means
            //          something different on Windows, so the host rewrites these sites (spec §4, §6.2).
            // dynamic: register-relative; cannot be rewritten statically.
            String cls = disp < 0 ? "dynamic" : (disp == 0 ? "tib" : "kpcr");
            Function f = getFunctionContaining(ins.getAddress());
            long fAddr = f == null ? 0 : f.getEntryPoint().getOffset();
            if (cls.equals("dynamic")) dynamicFsSites.add(new long[] { ins.getAddress().getOffset(), fAddr });
            rows.add(String.join(",", hex8(ins.getAddress().getOffset()), Integer.toString(b.length), hexBytes(b),
                    q(ins.toString()), disp < 0 ? "" : hex8(disp), f == null ? "" : hex8(fAddr),
                    f == null ? "" : q(f.getName()), cls));
        }
        writeCsv("fs_accesses.csv", "address,length,bytes,disasm,fs_offset,function_address,function,class", rows);
    }

    // ---- header_refs.csv --------------------------------------------------

    record HeaderRef(long from, long to, String row, boolean readWrite) {}

    /**
     * References into the XBE header page (base .. base+0xFFF). At runtime that page is the M2-D3 hybrid
     * (the XBE header plus "MZ", e_lfanew and a copy of the NT headers; M2 spec §3.2), so native reads of
     * the XBE header fields work, except for bytes 0x000-0x001 and 0x03C-0x03F and anything past the XBE
     * header's 0x988 bytes, which the hybrid changes. XDK code is skipped because it is not game code to
     * decompile; most of it (XAPI) runs natively and reads the header too. The CRT is kept, and the list shows
     * which native code depends on the header.
     */
    void exportHeaderRefs() throws Exception {
        long base = currentProgram.getImageBase().getOffset();
        AddressSet page = new AddressSet(toAddr(base), toAddr(base + 0xFFF));
        ReferenceManager rm = currentProgram.getReferenceManager();
        List<HeaderRef> refs = new ArrayList<>();
        // Walk the addresses in the page that are the target of some reference, then list the sources.
        AddressIterator it = rm.getReferenceDestinationIterator(page, true);
        while (it.hasNext()) {
            Address to = it.next();
            for (Reference r : getReferencesTo(to)) {
                Address from = r.getFromAddress();
                Function f = getFunctionContaining(from);
                if (f != null) {
                    String lib = libraryOf(f);
                    if (lib != null && !lib.equals("CRT")) continue;   // XDK code is not listed here
                } else if (XDK_SECTIONS.contains(sectionOf(from))) {
                    continue;
                }
                String type = r.getReferenceType().getName();
                String row = String.join(",", hex8(from.getOffset()), f == null ? "" : q(f.getName()),
                        hex8(to.getOffset()), type);
                refs.add(new HeaderRef(from.getOffset(), to.getOffset(), row,
                        type.equals("READ") || type.equals("WRITE")));
            }
        }
        // Sort explicitly: the iteration order above is by destination, but the file is sorted by source.
        refs.sort(Comparator.comparingLong(HeaderRef::from).thenComparingLong(HeaderRef::to));
        List<String> rows = new ArrayList<>();
        for (HeaderRef h : refs) {
            rows.add(h.row());
            if (h.readWrite()) headerReadWriteRows.add(h.row());
        }
        writeCsv("header_refs.csv", "address,function,target,ref_type", rows);
    }

    // ---- xdk.csv ----------------------------------------------------------

    // A redirect overwrites the function entry with a 5-byte JMP rel32, so a function needs >= 5 bytes.
    static final int MIN_PATCH_BYTES = 5;
    /** "0x%08X name (size)" of library functions too small to patch (read by the coverage report). */
    final List<String> tooSmall = new ArrayList<>();

    /**
     * Reads the hand-maintained redirect_overrides.csv (address,redirect,reason) from the output
     * directory: address -> "yes" | "no". Overrides beat the computed decision (spec §12.1), e.g. to force
     * redirect=yes for XDK functions that the natively-run XBE entry (0x00148023) and thread start routine
     * (0x00147FB4) call (AGENTS.md "native-root rule"). The reason column may contain commas, hence the
     * split limit of 3.
     */
    Map<Long, String> loadOverrides() throws Exception {
        Map<Long, String> m = new HashMap<>();
        File f = new File(outDir, "redirect_overrides.csv");
        if (!f.exists()) return m;
        List<String> lines = Files.readAllLines(f.toPath(), StandardCharsets.UTF_8);
        for (int i = 1; i < lines.size(); i++) {
            String line = lines.get(i).trim();
            if (line.isEmpty()) continue;
            String[] p = line.split(",", 3);
            m.put(Long.decode(p[0]), p[1]);
        }
        return m;
    }

    /** Ghidra's calling-convention name mapped to the spelling used in xdk.csv; anything else is "unknown". */
    static String callconv(Function f) {
        String c = f.getCallingConventionName();
        if (c == null) return "unknown";
        switch (c) {
            case "__stdcall": return "stdcall";
            case "__cdecl": return "cdecl";
            case "__thiscall": return "thiscall";
            case "__fastcall": return "fastcall";
            default: return "unknown";
        }
    }

    /**
     * The redirect rule (spec §12.1): a function must be redirected if it is referenced (call or data) from
     * code that is not XDK, or from data outside the XDK sections. "Not XDK" includes the CRT, because the
     * original CRT runs natively and calls into the XDK.
     */
    boolean referencedFromOutsideXdk(Function f) {
        for (Reference r : getReferencesTo(f.getEntryPoint())) {
            Address from = r.getFromAddress();
            // Skip references that do not originate in program memory. Ghidra adds a synthetic reference
            // from its EXTERNAL space to the program entry point; it is not a real caller and would make
            // the XBE entry look "referenced from outside".
            if (!from.isMemoryAddress()) continue;
            Function caller = getFunctionContaining(from);
            if (caller != null) {
                String lib = libraryOf(caller);
                if (lib == null || lib.equals("CRT")) return true;
            } else if (!XDK_SECTIONS.contains(sectionOf(from))) {
                return true;
            }
        }
        return false;
    }

    /**
     * Hex of the first instructions of f, whole instructions only, until at least MIN_PATCH_BYTES are
     * covered. The host compares these bytes with the XBE before writing its 5-byte JMP. Taking whole
     * instructions guarantees that the byte check covers every instruction the JMP touches (and would let a
     * later trampoline relocate them). The JMP itself may overwrite only part of the last instruction; the
     * leftover bytes after it never execute. If Ghidra has no instruction at an address, raw bytes are used.
     */
    String prologue(Function f) throws Exception {
        StringBuilder sb = new StringBuilder();
        Address a = f.getEntryPoint();
        int n = 0;
        while (n < MIN_PATCH_BYTES) {
            Instruction ins = getInstructionAt(a);
            byte[] b = ins == null ? getBytes(a, MIN_PATCH_BYTES - n) : ins.getBytes();
            sb.append(hexBytes(b));
            n += b.length;
            a = a.add(b.length);
        }
        return sb.toString();
    }

    /** Writes xdk.csv; returns the entry addresses with redirect=yes. */
    Set<Long> exportXdk() throws Exception {
        Map<Long, String> overrides = loadOverrides();
        Set<Long> redirected = new HashSet<>();
        List<String> rows = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.isExternal()) continue;
            String lib = libraryOf(f);
            if (lib == null) continue;
            long addr = f.getEntryPoint().getOffset();
            long size = sizeOf(f);
            // Spec §12.1: CRT is never redirected (the original CRT runs), functions shorter than 5 bytes
            // cannot hold the JMP and run natively, everything else follows the reference rule. An
            // override then wins over all of that.
            boolean yes = !lib.equals("CRT") && size >= MIN_PATCH_BYTES && referencedFromOutsideXdk(f);
            if (!lib.equals("CRT") && size < MIN_PATCH_BYTES) tooSmall.add(hex8(addr) + " " + f.getName() + " (" + size + " bytes)");
            String ov = overrides.get(addr);
            if (ov != null) yes = ov.equals("yes");
            if (yes) redirected.add(addr);
            rows.add(String.join(",", hex8(addr), q(f.getName()), lib, callconv(f), yes ? "yes" : "no", prologue(f)));
        }
        writeCsv("xdk.csv", "address,name,library,callconv,redirect,prologue", rows);
        return redirected;
    }

    // ---- xdk_coverage.md ----------------------------------------------------

    static boolean isUnnamed(String name) {
        return isGeneratedName(name);
    }

    /** True for names we gave ourselves in the form <library>__<ghidra name> (spec §12.1, AGENTS.md). */
    static boolean isPrefixed(String name) {
        return name.matches("^(xapi|d3d|dsound|xgraph|crt)__.*");
    }

    /** True if f references any slot of the kernel thunk table [thunkLo, thunkHi): it calls a kernel import. */
    boolean callsKernel(Function f, long thunkLo, long thunkHi) {
        for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true)) {
            for (Reference r : ins.getReferencesFrom()) {
                long to = r.getToAddress().getOffset();
                if (to >= thunkLo && to < thunkHi) return true;
            }
        }
        return false;
    }

    /** True if f has at least one caller and every caller is XDK code (so f is probably library-internal). */
    boolean onlyXdkCallers(Function f) {
        int n = 0;
        for (Reference r : getReferencesTo(f.getEntryPoint())) {
            if (!r.getFromAddress().isMemoryAddress()) continue;
            Function caller = getFunctionContaining(r.getFromAddress());
            if (caller == null) return false;
            String lib = libraryOf(caller);
            if (lib == null || lib.equals("CRT")) return false;
            n++;
        }
        return n > 0;
    }

    void exportCoverage(Set<Long> redirected) throws Exception {
        List<Function> all = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) if (!f.isExternal()) all.add(f);
        String[] libs = new String[all.size()];
        for (int i = 0; i < all.size(); i++) libs[i] = libraryOf(all.get(i));

        // [thunkLo, thunkHi) is the thunk table: walk to its zero terminator.
        long thunkLo = thunkTableAddress();
        long thunkHi = thunkLo;
        while ((currentProgram.getMemory().getInt(toAddr(thunkHi)) & 0xFFFFFFFFL) != 0) thunkHi += 4;

        Map<String, int[]> counts = new TreeMap<>();   // library -> {total, named, prefixed, unnamed}
        List<String> inXdkSections = new ArrayList<>(), kernelCallers = new ArrayList<>(),
                xdkOnlyCallers = new ArrayList<>(), sandwiched = new ArrayList<>();
        for (int i = 0; i < all.size(); i++) {
            Function f = all.get(i);
            String name = f.getName();
            String sec = sectionOf(f.getEntryPoint());
            String desc = hex8(f.getEntryPoint().getOffset()) + " " + name;
            if (libs[i] != null) {
                int[] c = counts.computeIfAbsent(libs[i], k -> new int[4]);
                c[0]++;
                c[isUnnamed(name) ? 3 : isPrefixed(name) ? 2 : 1]++;
                if (isUnnamed(name) && XDK_SECTIONS.contains(sec)) inXdkSections.add(desc + " (" + sec + ")");
                continue;
            }
            // Only unnamed .text functions can hide library code (unnamed ones in XDK sections were handled
            // above); the three heuristics below flag them for manual review (spec §12.1, deliverable 2).
            if (!sec.equals(".text")) continue;
            if (callsKernel(f, thunkLo, thunkHi)) kernelCallers.add(desc);
            if (onlyXdkCallers(f)) xdkOnlyCallers.add(desc);
            // "Sandwiched": walk to the nearest named library function on each side; if both belong to the
            // same library and are within 0x2000 bytes, this function is probably part of that library.
            int p = i - 1, n = i + 1;
            while (p >= 0 && (libs[p] == null || isUnnamed(all.get(p).getName()))) p--;
            while (n < all.size() && (libs[n] == null || isUnnamed(all.get(n).getName()))) n++;
            if (p >= 0 && n < all.size() && libs[p].equals(libs[n])
                    && f.getEntryPoint().subtract(all.get(p).getEntryPoint()) <= 0x2000
                    && all.get(n).getEntryPoint().subtract(f.getEntryPoint()) <= 0x2000) {
                sandwiched.add(desc + " (between " + all.get(p).getName() + " and " + all.get(n).getName() + ", " + libs[p] + ")");
            }
        }
        // Dynamic fs: sites inside redirected functions vanish behind the JMP, so only the others are a
        // problem for the host (spec §12.1 acceptance).
        List<String> dynamicOutside = new ArrayList<>();
        for (long[] s : dynamicFsSites) {
            if (!redirected.contains(s[1])) dynamicOutside.add(hex8(s[0]) + " in function " + hex8(s[1]));
        }

        StringBuilder md = new StringBuilder();
        md.append("# XDK coverage\n\nGenerated by `tools/ghidra/ExportSymbols.java`; do not edit by hand.\n\n");
        md.append("| Library | Total | Named | Prefixed | Unnamed |\n|---|---|---|---|---|\n");
        for (Map.Entry<String, int[]> e : counts.entrySet()) {
            int[] c = e.getValue();
            md.append("| ").append(e.getKey()).append(" | ").append(c[0]).append(" | ").append(c[1])
              .append(" | ").append(c[2]).append(" | ").append(c[3]).append(" |\n");
        }
        section(md, "Unnamed functions in XDK sections",
                "XDK-internal helpers whose library is known from the section. They are only reached through "
                + "XDK entry points, which are redirected; any that are referenced from outside the XDK are "
                + "already redirect=yes and trap.", inXdkSections);
        section(md, "Unnamed .text functions that call kernel imports",
                "Candidates for XAPILIB/CRT code; game code rarely calls the kernel directly.", kernelCallers);
        section(md, "Unnamed .text functions called only from XDK functions", "Likely library internals.", xdkOnlyCallers);
        section(md, "Unnamed .text functions between two named functions of the same library",
                "Within 0x2000 bytes of both neighbors.", sandwiched);
        section(md, "Library functions too small to patch (run natively)", "Fewer than 5 bytes.", tooSmall);
        section(md, "Register-relative fs: accesses outside redirected functions",
                "The host refuses to start while this list is non-empty; each needs an investigation note in gap_notes.md.",
                dynamicOutside);
        section(md, "Header-page READ/WRITE references outside XDK",
                "Non-XDK code reading the XBE header page at 0x10000. At runtime that page is the M2-D3 hybrid (the XBE header plus \"MZ\", e_lfanew and a copy of the NT headers), so these reads see the real XBE header, except for bytes 0x000-0x001 and 0x03C-0x03F and anything past the XBE header's 0x988 bytes (M2 spec section 3.2); a read of those would need a patch.",
                headerReadWriteRows);
        try (Writer w = Files.newBufferedWriter(new File(outDir, "xdk_coverage.md").toPath(), StandardCharsets.UTF_8)) {
            w.write(md.toString());
        }
    }

    static void section(StringBuilder md, String title, String note, List<String> items) {
        md.append("\n## ").append(title).append(" (").append(items.size()).append(")\n\n").append(note).append("\n\n");
        if (items.isEmpty()) md.append("_none_\n");
        for (String s : items) md.append("- ").append(s).append("\n");
    }

    // ---- calls.csv and discovered_functions.csv (spec M12-D1, D2) ----------

    /**
     * One reference from code or data to code, before its caller and detail columns are known. Kinds:
     * call, jump (a direct unconditional jump; written as "tail" only when it leaves its function), vcall,
     * indirect, import, data, imm.
     */
    record Site(long site, String kind, long target, String detail) {}

    /** A function Ghidra never defined: [entry, end), with the reference that found it. */
    record Discovered(long entry, long end, String evidence) {}

    // A body walk stops after this many bytes: no game function is near it (the largest is 0x1720 bytes).
    static final long MAX_DISCOVERED_BYTES = 0x10000;
    // The XBE's code and data sections. Ghidra's XBE loader marks .rdata, .data and DOLBY executable too, so block
    // permissions cannot tell code from data; the section names can (spec §4). DOLBY holds the audio DSP's own code,
    // not x86, and the header page holds no pointers to code.
    static final Set<String> CODE_SECTIONS = Set.of(".text", "D3D", "DSOUND", "MMATRIX", "XGRPH", "XPP");
    static final Set<String> DATA_SECTIONS = Set.of(".rdata", ".data");

    boolean inCodeSection(long v) {
        if (v <= 0 || v > 0xFFFFFFFFL) return false;
        MemoryBlock b = currentProgram.getMemory().getBlock(toAddr(v));
        return b != null && CODE_SECTIONS.contains(b.getName());
    }

    boolean inDataSection(long v) {
        if (v <= 0 || v > 0xFFFFFFFFL) return false;
        MemoryBlock b = currentProgram.getMemory().getBlock(toAddr(v));
        return b != null && DATA_SECTIONS.contains(b.getName());
    }

    /** True when v is the address of an instruction in a code section. */
    boolean isInstructionStart(long v) {
        return inCodeSection(v) && getInstructionAt(toAddr(v)) != null;
    }

    /**
     * The site of a computed call or jump: "import" through the kernel thunk table (target the slot, detail the
     * ordinal), "vcall" through [reg + disp] (detail the displacement: the virtual-call registry's slot offset), and
     * "indirect" for anything else (a register, or a pointer in a global).
     */
    Site computedSite(Instruction ins, long thunkLo, long thunkHi) throws Exception {
        long site = ins.getAddress().getOffset();
        int type = ins.getOperandType(0);
        boolean memory = !OperandType.isRegister(type) || OperandType.isDynamic(type);
        Register base = null;
        long disp = 0;
        for (Object o : ins.getOpObjects(0)) {
            if (o instanceof Register r) base = r;
            else if (o instanceof Scalar s) disp = s.getUnsignedValue();
            else if (o instanceof Address a) disp = a.getOffset();
        }
        if (memory && base == null && disp >= thunkLo && disp < thunkHi) {
            long ordinal = currentProgram.getMemory().getInt(toAddr(disp)) & 0x7FFFFFFFL;
            return new Site(site, "import", disp, Long.toString(ordinal));
        }
        if (memory && base != null && OperandType.isDynamic(type)) return new Site(site, "vcall", 0, "0x" + Long.toHexString(disp).toUpperCase());
        return new Site(site, "indirect", 0, "");
    }

    /**
     * Every reference to code (spec M12-D1). Instructions come from the code sections in address order, data from
     * the data sections read as aligned dwords, so the result does not depend on how Ghidra typed the data. A run of code pointers in data is a "vtable" when code stores the run's first address at [reg]
     * (MOV dword ptr [reg], imm32: a constructor), a "table" otherwise.
     */
    List<Site> collectSites(long thunkLo, long thunkHi) throws Exception {
        List<Site> sites = new ArrayList<>();
        Set<Long> vtableStarts = new HashSet<>();
        Memory mem = currentProgram.getMemory();
        for (MemoryBlock b : mem.getBlocks()) {
            if (!CODE_SECTIONS.contains(b.getName())) continue;
            for (Instruction ins : currentProgram.getListing().getInstructions(new AddressSet(b.getStart(), b.getEnd()), true)) {
                long site = ins.getAddress().getOffset();
                FlowType ft = ins.getFlowType();
                Address[] flows = ins.getFlows();
                Set<Long> flowTargets = new HashSet<>();
                for (Address t : flows) flowTargets.add(t.getOffset());
                if (ft.isCall()) {
                    if (ft.isComputed()) sites.add(computedSite(ins, thunkLo, thunkHi));
                    else for (Address t : flows) sites.add(new Site(site, "call", t.getOffset(), ""));
                } else if (ft.isJump() && ft.isUnConditional()) {
                    if (!ft.isComputed()) {
                        for (Address t : flows) sites.add(new Site(site, "jump", t.getOffset(), ""));
                    } else if (flows.length == 0) {
                        // A computed jump with no recovered table: a jump through a register or a pointer, or an
                        // import reached by JMP. A recovered switch (flows to its cases) stays inside its function.
                        sites.add(computedSite(ins, thunkLo, thunkHi));
                    }
                }
                for (int i = 0; i < ins.getNumOperands(); i++) {
                    for (Object o : ins.getOpObjects(i)) {
                        if (!(o instanceof Scalar s)) continue;
                        long v = s.getUnsignedValue();
                        if (!flowTargets.contains(v) && isInstructionStart(v)) sites.add(new Site(site, "imm", v, ""));
                    }
                }
                // MOV dword ptr [reg], imm32 with the immediate in a data block: a constructor storing its vtable.
                if (ins.getMnemonicString().equals("MOV") && ins.getNumOperands() == 2
                        && OperandType.isDynamic(ins.getOperandType(0))) {
                    Object[] dst = ins.getOpObjects(0), src = ins.getOpObjects(1);
                    if (dst.length == 1 && dst[0] instanceof Register && src.length == 1 && src[0] instanceof Scalar s) {
                        long v = s.getUnsignedValue();
                        if (inDataSection(v)) vtableStarts.add(v);
                    }
                }
            }
        }
        for (MemoryBlock b : mem.getBlocks()) {
            if (!DATA_SECTIONS.contains(b.getName()) || !b.isInitialized()) continue;
            long start = (b.getStart().getOffset() + 3) & ~3L;
            long end = b.getEnd().getOffset() + 1;   // exclusive
            if (end - start < 4) continue;
            byte[] bytes = new byte[(int) (end - start)];
            mem.getBytes(toAddr(start), bytes);
            boolean inRun = false, runIsVtable = false;
            for (int i = 0; i + 4 <= bytes.length; i += 4) {
                long v = le32(bytes, i);
                if (!isInstructionStart(v)) {
                    inRun = false;
                    continue;
                }
                if (!inRun) runIsVtable = vtableStarts.contains(start + i);
                inRun = true;
                sites.add(new Site(start + i, "data", v, runIsVtable ? "vtable" : "table"));
            }
        }
        return sites;
    }

    /**
     * True when `entry` begins a function by its surroundings: the code before it ends with an instruction that
     * does not fall through (RET, JMP), possibly followed by alignment padding: 90 or CC bytes, NOP or INT3
     * instructions, MSVC's filler LEAs (LEA reg,[reg+0]), MOV EDI,EDI, or MSVC's padding jump to `entry`; or it
     * follows data Ghidra defined there, a switch table.
     */
    boolean atBoundary(long entry) throws Exception {
        Memory mem = currentProgram.getMemory();
        MemoryBlock block = mem.getBlock(toAddr(entry));
        long a = entry;
        for (int guard = 0; guard < 32; guard++) {
            if (a <= block.getStart().getOffset()) return true;
            Instruction prev = getInstructionContaining(toAddr(a - 1));
            if (prev == null) {
                // A switch table: MSVC puts a function's jump tables after its last instruction, so code that follows
                // a table Ghidra defined starts a function (0x00038B10 follows 0x00038890's table and its padding).
                if (getDataContaining(toAddr(a - 1)) != null) return true;
                int x = mem.getByte(toAddr(a - 1)) & 0xFF;
                if (x == 0x90 || x == 0xCC) {
                    a--;
                    continue;
                }
                return false;
            }
            if (prev.getAddress().getOffset() + prev.getLength() != a) return false;
            if (isPadding(prev, entry)) {
                a = prev.getAddress().getOffset();
                continue;
            }
            return !prev.getFlowType().hasFallthrough();
        }
        return false;
    }

    static boolean isPadding(Instruction ins, long entry) {
        String m = ins.getMnemonicString();
        if (m.equals("NOP") || m.equals("INT3")) return true;
        if (m.equals("MOV") && ins.toString().equals("MOV EDI,EDI")) return true;
        if (m.equals("LEA")) {
            // LEA r,[r] or LEA r,[r + 0]: the same register on both sides and no displacement.
            Object[] dst = ins.getOpObjects(0), src = ins.getOpObjects(1);
            if (dst.length != 1 || !(dst[0] instanceof Register r)) return false;
            boolean sameBase = false;
            for (Object o : src) {
                if (o instanceof Register s && s.equals(r)) sameBase = true;
                else if (o instanceof Scalar s && s.getValue() != 0) return false;
                else if (o instanceof Register) return false;
            }
            return sameBase;
        }
        if (m.equals("JMP")) {
            Address[] flows = ins.getFlows();
            return flows.length == 1 && flows[0].getOffset() == entry;
        }
        return false;
    }

    /**
     * The body of a discovered function: the instructions reached from `entry` through fall-through, branches,
     * jumps and recovered switch cases (calls are not followed), stopping at code a Ghidra function owns and at the
     * entries in `stops`. Returns the reached instruction addresses; their extent is the function's.
     */
    Set<Long> bodyOf(long entry, Set<Long> stops) {
        Set<Long> reached = new HashSet<>();
        java.util.ArrayDeque<Long> work = new java.util.ArrayDeque<>();
        work.push(entry);
        while (!work.isEmpty()) {
            long a = work.pop();
            if (reached.contains(a) || a < entry || a >= entry + MAX_DISCOVERED_BYTES) continue;
            if (a != entry && stops.contains(a)) continue;
            Address addr = toAddr(a);
            if (getFunctionContaining(addr) != null) continue;
            Instruction ins = getInstructionAt(addr);
            if (ins == null) continue;
            reached.add(a);
            Address next = ins.getFallThrough();
            if (next != null) work.push(next.getOffset());
            if (!ins.getFlowType().isCall()) for (Address t : ins.getFlows()) work.push(t.getOffset());
        }
        return reached;
    }

    /**
     * Functions Ghidra never defined (spec M12-D2). A candidate is the target of a call, or a 16-byte-aligned
     * target of a data or imm reference (MSVC aligns function entries to 16; case labels and other inner code rarely
     * are), that no Ghidra function covers and that sits at a boundary. Candidates are taken in address order; one
     * reached by an earlier candidate's body is inner code, and is dropped unless a call targets it. A body never
     * runs into the next function's entry.
     */
    List<Discovered> discover(List<Site> sites) throws Exception {
        TreeMap<Long, String> evidence = new TreeMap<>();   // candidate -> "kind@site" of its first reference
        Set<Long> callTargets = new HashSet<>();
        for (Site s : sites) {
            boolean call = s.kind().equals("call");
            boolean pointer = s.kind().equals("data") || s.kind().equals("imm");
            if (!call && !(pointer && s.target() % 16 == 0)) continue;
            long t = s.target();
            if (!isInstructionStart(t) || getFunctionContaining(toAddr(t)) != null) continue;
            if (call) callTargets.add(t);
            String e = s.kind() + "@" + hex8(s.site());
            String old = evidence.get(t);
            if (old == null || Long.decode(old.substring(old.indexOf('@') + 1)) > s.site()) evidence.put(t, e);
        }
        // Entries that always stop a body walk: the call targets, and every Ghidra function (handled in bodyOf).
        List<Discovered> found = new ArrayList<>();
        Set<Long> inner = new HashSet<>();
        for (Map.Entry<Long, String> c : evidence.entrySet()) {
            long entry = c.getKey();
            if (!atBoundary(entry)) continue;
            if (inner.contains(entry) && !callTargets.contains(entry)) continue;
            Set<Long> body = bodyOf(entry, callTargets);
            long end = entry;
            for (long a : body) end = Math.max(end, a + getInstructionAt(toAddr(a)).getLength());
            inner.addAll(body);
            found.add(new Discovered(entry, end, c.getValue()));
        }
        // No body runs into the next function: neither a later discovered entry nor a Ghidra function.
        List<Discovered> clipped = new ArrayList<>();
        for (int i = 0; i < found.size(); i++) {
            Discovered d = found.get(i);
            long end = d.end();
            if (i + 1 < found.size()) end = Math.min(end, found.get(i + 1).entry());
            Function next = getFunctionAfter(toAddr(d.entry()));
            if (next != null) end = Math.min(end, next.getEntryPoint().getOffset());
            clipped.add(new Discovered(d.entry(), end, d.evidence()));
        }
        return clipped;
    }

    void exportCallGraph() throws Exception {
        long thunkLo = thunkTableAddress();
        long thunkHi = thunkLo;
        while ((currentProgram.getMemory().getInt(toAddr(thunkHi)) & 0xFFFFFFFFL) != 0) thunkHi += 4;
        List<Site> sites = collectSites(thunkLo, thunkHi);
        List<Discovered> discovered = discover(sites);

        TreeMap<Long, Discovered> byEntry = new TreeMap<>();
        for (Discovered d : discovered) byEntry.put(d.entry(), d);
        List<String> rows = new ArrayList<>();
        for (Discovered d : discovered) {
            String section = sectionOf(toAddr(d.entry()));
            String library = libraryOverrides.containsKey(d.entry()) ? libraryOverrides.get(d.entry())
                                                                       : libraryOf("FUN_", section);
            rows.add(String.join(",", hex8(d.entry()), Long.toString(d.end() - d.entry()), section,
                    originOf(library), d.evidence()));
        }
        writeCsv("discovered_functions.csv", "address,size,section,origin,evidence", rows);

        // The caller of a site is the Ghidra function or the discovered function that contains it. A direct jump is
        // a tail call when it leaves that function; inside it, it is control flow and not listed.
        List<String[]> out = new ArrayList<>();
        for (Site s : sites) {
            long[] caller = containing(s.site(), byEntry);
            String kind = s.kind();
            String detail = s.detail();
            if (kind.equals("jump")) {
                if (caller == null) {
                    if (!isEntry(s.target(), byEntry)) continue;   // a jump in code no function owns
                } else if (s.target() >= caller[0] && s.target() < caller[1]) {
                    continue;
                }
                kind = "tail";
            }
            if (kind.equals("call") || kind.equals("tail")) detail = isEntry(s.target(), byEntry) ? "entry" : "inside";
            boolean dataSite = kind.equals("data");
            out.add(new String[] { hex8(s.site()), dataSite || caller == null ? "" : hex8(caller[0]), kind,
                    kind.equals("vcall") || kind.equals("indirect") ? "" : hex8(s.target()), detail });
        }
        out.sort(Comparator.<String[], String>comparing(r -> r[0]).thenComparing(r -> r[2]).thenComparing(r -> r[3]));
        List<String> lines = new ArrayList<>();
        for (String[] r : out) lines.add(String.join(",", r[0], r[1], r[3], r[2], r[4]));
        writeCsv("calls.csv", "site,caller,target,kind,detail", lines);
    }

    /** True when a Ghidra function or a discovered function starts at v. */
    boolean isEntry(long v, TreeMap<Long, Discovered> byEntry) {
        return byEntry.containsKey(v) || getFunctionAt(toAddr(v)) != null;
    }

    /** {entry, end} of the Ghidra or discovered function containing v, or null. */
    long[] containing(long v, TreeMap<Long, Discovered> byEntry) {
        if (!inCodeSection(v)) return null;
        Address a = toAddr(v);
        Function f = getFunctionContaining(a);
        if (f != null) return new long[] { f.getEntryPoint().getOffset(), f.getBody().getMaxAddress().getOffset() + 1 };
        Map.Entry<Long, Discovered> d = byEntry.floorEntry(v);
        if (d != null && v < d.getValue().end()) return new long[] { d.getKey(), d.getValue().end() };
        return null;
    }
}
