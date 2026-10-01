// Exports the symbol data the JSRF host needs from the current program (default.xbe).
// Usage: one script argument = output directory (spaces allowed; all args are joined),
// or no arguments to be prompted. Output is deterministic: address order, LF, UTF-8.
// Spec: docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md §12.1
// @category JSRF
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressIterator;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.ExternalReference;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceManager;
import ghidra.program.model.symbol.Symbol;
import java.io.File;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.Set;

public class ExportSymbols extends GhidraScript {
    static final Set<String> XDK_SECTIONS = Set.of("D3D", "DSOUND", "XGRPH", "XPP");
    static final long THUNK_KEY_RETAIL = 0x5B6D40B6L;
    static final long THUNK_KEY_DEBUG = 0xEFB1F152L;

    private File outDir;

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
        exportFunctions();
        exportKernelImports();
        exportFsAccesses();
        exportHeaderRefs();
        println("JSRF symbols exported to " + outDir);
    }

    // ---- classification (spec §12.1, xdk.csv column notes) ----------------

    /** True for names Ghidra generates for unnamed code (the game's own code has no symbols). */
    static boolean isGeneratedName(String n) {
        return n.startsWith("FUN_") || n.startsWith("thunk_FUN_") || n.startsWith("caseD_")
                || n.startsWith("switchD_") || n.startsWith("LAB_") || n.equals("default");
    }

    /** Library a function belongs to, or null for game code. */
    static String libraryOf(String name, String section) {
        if (name.startsWith("FID_conflict:")) name = name.substring("FID_conflict:".length());
        if (section.equals("D3D")) return "D3D8";
        if (section.equals("DSOUND")) return "DSOUND";
        if (section.equals("XGRPH")) return "XGRAPHC";
        if (section.equals("XPP")) return "XAPILIB";
        if (isGeneratedName(name)) return null;
        if (name.startsWith("D3D") || name.startsWith("CDevice") || name.startsWith("CMiniport")
                || name.startsWith("d3d__")) return "D3D8";
        if (name.startsWith("DirectSound") || name.startsWith("CDirectSound") || name.startsWith("IDirectSound")
                || name.startsWith("CMcpx") || name.startsWith("DSound") || name.startsWith("XAudio")
                || name.startsWith("dsound__")) return "DSOUND";
        if ((name.startsWith("XG") && !name.startsWith("XGet")) || name.startsWith("xgraph__")) return "XGRAPHC";
        if (name.startsWith("_") || name.startsWith("?") || name.startsWith("crt__")) return "CRT";
        return "XAPILIB";
    }

    String sectionOf(Address a) {
        MemoryBlock b = currentProgram.getMemory().getBlock(a);
        return b == null ? "" : b.getName();
    }

    String libraryOf(Function f) {
        return libraryOf(f.getName(), sectionOf(f.getEntryPoint()));
    }

    static String originOf(String library) {
        if (library == null) return "game";
        return library.equals("CRT") ? "crt" : "xdk";
    }

    static long sizeOf(Function f) {
        return f.getBody().getMaxAddress().subtract(f.getEntryPoint()) + 1;
    }

    // ---- output helpers ---------------------------------------------------

    static String q(String s) {
        if (s.contains(",") || s.contains("\"") || s.contains("\n")) {
            return "\"" + s.replace("\"", "\"\"") + "\"";
        }
        return s;
    }

    static String hex8(long v) {
        return String.format("0x%08X", v);
    }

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
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.isExternal()) continue;
            String section = sectionOf(f.getEntryPoint());
            rows.add(String.join(",", hex8(f.getEntryPoint().getOffset()), Long.toString(sizeOf(f)),
                    q(f.getName()), section, originOf(libraryOf(f.getName(), section))));
        }
        writeCsv("functions.csv", "address,size,name,section,origin", rows);
    }

    // ---- kernel_imports.csv -----------------------------------------------

    long thunkTableAddress() throws Exception {
        Memory mem = currentProgram.getMemory();
        long base = currentProgram.getImageBase().getOffset();
        long enc = mem.getInt(toAddr(base + 0x158)) & 0xFFFFFFFFL;
        long retail = enc ^ THUNK_KEY_RETAIL;
        if (mem.getBlock(toAddr(retail)) != null) return retail;
        return enc ^ THUNK_KEY_DEBUG;
    }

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
        for (int slot = 0; slot < 1024; slot++) {
            Address a = toAddr(thunk + 4L * slot);
            long v = mem.getInt(a) & 0xFFFFFFFFL;
            if (v == 0) break;
            rows.add(String.join(",", Integer.toString(slot), hex8(a.getOffset()),
                    Long.toString(v & 0x7FFFFFFFL), q(kernelImportName(a))));
        }
        writeCsv("kernel_imports.csv", "slot,thunk_address,ordinal,name", rows);
    }

    // ---- fs_accesses.csv --------------------------------------------------

    static boolean isPrefix(int x) {
        return x == 0x26 || x == 0x2E || x == 0x36 || x == 0x3E || x == 0x64 || x == 0x65
                || x == 0x66 || x == 0x67 || x == 0xF0 || x == 0xF2 || x == 0xF3;
    }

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

    void exportHeaderRefs() throws Exception {
        long base = currentProgram.getImageBase().getOffset();
        AddressSet page = new AddressSet(toAddr(base), toAddr(base + 0xFFF));
        ReferenceManager rm = currentProgram.getReferenceManager();
        List<HeaderRef> refs = new ArrayList<>();
        AddressIterator it = rm.getReferenceDestinationIterator(page, true);
        while (it.hasNext()) {
            Address to = it.next();
            for (Reference r : getReferencesTo(to)) {
                Address from = r.getFromAddress();
                Function f = getFunctionContaining(from);
                if (f != null) {
                    String lib = libraryOf(f);
                    if (lib != null && !lib.equals("CRT")) continue;   // XDK code is replaced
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
        refs.sort(Comparator.comparingLong(HeaderRef::from).thenComparingLong(HeaderRef::to));
        List<String> rows = new ArrayList<>();
        for (HeaderRef h : refs) {
            rows.add(h.row());
            if (h.readWrite()) headerReadWriteRows.add(h.row());
        }
        writeCsv("header_refs.csv", "address,function,target,ref_type", rows);
    }
}
