// Decompile functions by RVA without auto-analysis. args: <list file> <out dir> [names file]
// List: one hex RVA per line. Names file: "rva name" per line, applied as labels first.
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import java.nio.file.*;
import java.util.*;
public class Dec extends GhidraScript {
  Address at(String h) { return currentProgram.getImageBase().add(Long.decode(h.trim())); }
  Function fn(Address a) {
    Function f = getFunctionAt(a);
    if (f != null) return f;
    new DisassembleCommand(a, null, true).applyTo(currentProgram, monitor);
    new CreateFunctionCmd(a).applyTo(currentProgram, monitor);
    return getFunctionAt(a);
  }
  public void run() throws Exception {
    String[] a = getScriptArgs();
    if (a.length > 2) for (String l : Files.readAllLines(Paths.get(a[2]))) {
      String[] p = l.trim().split("\\s+"); if (p.length < 2) continue;
      Function f = fn(at(p[0])); if (f != null) f.setName(p[1], ghidra.program.model.symbol.SourceType.USER_DEFINED);
      else createLabel(at(p[0]), p[1], true);
    }
    DecompInterface d = new DecompInterface(); d.openProgram(currentProgram);
    DecompileOptions o = new DecompileOptions(); o.setMaxPayloadMBytes(200); o.setMaxInstructions(400000); d.setOptions(o);
    for (String l : Files.readAllLines(Paths.get(a[0]))) {
      if (l.isBlank()) continue;
      Function f = fn(at(l)); if (f == null) { println("no function " + l); continue; }
      DecompileResults r = d.decompileFunction(f, 600, monitor);
      Files.writeString(Paths.get(a[1], l.trim() + ".c"), r.getDecompiledFunction() == null ? "FAIL " + r.getErrorMessage() : r.getDecompiledFunction().getC());
    }
  }
}
