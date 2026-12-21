# Turns "gooseify_123.dll+0x1a2b" offsets (from a crash in gooseify.log or a Windows crash
# report) into function names, using build\Release\gooseify.pdb.
# Run it before rebuilding: the PDB has to come from the same build as the DLL that crashed.
#
#   .\tools\symbolize.ps1 0x37ab0 0xa1f7d
param([Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)][string[]]$Offsets)

$root = Split-Path $PSScriptRoot -Parent
$dll = Join-Path $root 'build\Release\gooseify.dll'
if (-not (Test-Path $dll)) { throw "no $dll; build first" }

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class Dbg {
    [DllImport("dbghelp.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern bool SymInitializeW(IntPtr process, string searchPath, bool invade);
    [DllImport("dbghelp.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern ulong SymLoadModuleExW(IntPtr process, IntPtr file, string image, string module, ulong baseOfDll, uint size, IntPtr data, uint flags);
    [DllImport("dbghelp.dll", SetLastError = true)]
    public static extern bool SymFromAddr(IntPtr process, ulong address, out ulong displacement, IntPtr symbol);
    [DllImport("dbghelp.dll")]
    public static extern uint SymSetOptions(uint options);
    [DllImport("dbghelp.dll", SetLastError = true)]
    public static extern bool SymGetLineFromAddr64(IntPtr process, ulong address, out uint displacement, ref IMAGEHLP_LINE64 line);
    [StructLayout(LayoutKind.Sequential)]
    public struct IMAGEHLP_LINE64 { public uint SizeOfStruct; public IntPtr Key; public uint LineNumber; public IntPtr FileName; public ulong Address; }

    public static string Lookup(IntPtr proc, ulong addr) {
        const int maxName = 512;
        IntPtr buf = Marshal.AllocHGlobal(88 + maxName);
        try {
            for (int i = 0; i < 88 + maxName; i++) Marshal.WriteByte(buf, i, 0);
            Marshal.WriteInt32(buf, 0, 88);        // SizeOfStruct of SYMBOL_INFO
            Marshal.WriteInt32(buf, 80, maxName);  // MaxNameLen
            ulong disp;
            if (!SymFromAddr(proc, addr, out disp, buf)) return "?";
            string name = Marshal.PtrToStringAnsi(IntPtr.Add(buf, 84));
            string where = "";
            var line = new IMAGEHLP_LINE64(); line.SizeOfStruct = (uint)Marshal.SizeOf(line);
            uint ld;
            if (SymGetLineFromAddr64(proc, addr, out ld, ref line))
                where = "  (" + System.IO.Path.GetFileName(Marshal.PtrToStringAnsi(line.FileName)) + ":" + line.LineNumber + ")";
            return name + "+0x" + disp.ToString("x") + where;
        } finally { Marshal.FreeHGlobal(buf); }
    }
}
'@

$proc = [IntPtr]4242  # any unique handle value works when we don't invade a real process
[void][Dbg]::SymSetOptions(0x2 -bor 0x10)  # SYMOPT_UNDNAME | SYMOPT_LOAD_LINES
if (-not [Dbg]::SymInitializeW($proc, (Split-Path $dll), $false)) { throw 'SymInitialize failed' }
$base = [UInt64]6442450944  # 0x180000000, the DLL's preferred base
if ([Dbg]::SymLoadModuleExW($proc, [IntPtr]::Zero, $dll, 'gooseify', $base, 0, [IntPtr]::Zero, 0) -eq 0) { throw 'loading symbols failed' }

foreach ($o in $Offsets) {
    $off = [Convert]::ToUInt64(($o -replace '^.*\+', '' -replace '^0x', ''), 16)
    '{0,-10} {1}' -f ('0x{0:x}' -f $off), [Dbg]::Lookup($proc, $base + $off)
}
