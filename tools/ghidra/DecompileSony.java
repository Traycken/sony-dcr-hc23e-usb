// Ghidra headless post-script: decompile selected routines from sonypvs1.sys.
// Arguments: output-file [address:name ...]

import java.io.File;
import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.util.task.ConsoleTaskMonitor;

public class DecompileSony extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            throw new IllegalArgumentException("output-file and address:name pairs required");
        }

        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        try (PrintWriter output = new PrintWriter(new File(args[0]), "UTF-8")) {
            for (int i = 1; i < args.length; ++i) {
                String[] pair = args[i].split(":", 2);
                Address address = toAddr(pair[0]);
                String name = pair.length == 2 ? pair[1] : "sub_" + pair[0];
                Function function = getFunctionAt(address);
                if (function == null) {
                    disassemble(address);
                    function = createFunction(address, name);
                } else {
                    function.setName(name, ghidra.program.model.symbol.SourceType.USER_DEFINED);
                }
                output.println("\n/* ===== " + name + " @ " + address + " ===== */\n");
                if (function == null) {
                    output.println("/* Function creation failed. */");
                    continue;
                }
                DecompileResults result = decompiler.decompileFunction(
                    function, 120, new ConsoleTaskMonitor());
                if (result.decompileCompleted()) {
                    output.println(result.getDecompiledFunction().getC());
                } else {
                    output.println("/* " + result.getErrorMessage() + " */");
                }
            }
        } finally {
            decompiler.dispose();
        }
    }
}
