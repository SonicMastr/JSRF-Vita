// Exports the symbol data the JSRF host needs from the current program (default.xbe).
// Usage: one script argument = output directory (spaces allowed; all args are joined),
// or no arguments to be prompted. Output is deterministic: address order, LF, UTF-8.
// Spec: docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md §12.1
// @category JSRF
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.ExternalReference;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;
import java.io.File;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Set;

public class ExportSymbols extends GhidraScript {
    static final Set<String> XDK_SECTIONS = Set.of("D3D", "DSOUND", "XGRPH", "XPP");
    static final long THUNK_KEY_RETAIL = 0x5B6D40B6L;
    static final long THUNK_KEY_DEBUG = 0xEFB1F152L;

    private File outDir;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        outDir = args.length > 0 ? new File(String.join(" ", args))
                                 : askDirectory("JSRF symbols output directory", "Export");
        outDir.mkdirs();
        exportFunctions();
        exportKernelImports();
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
}
