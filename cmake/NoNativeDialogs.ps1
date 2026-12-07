if ($IsWindows) {
    if (-not ("NativeErrorMode" -as [type])) {
        Add-Type -TypeDefinition @"
using System.Runtime.InteropServices;
public static class NativeErrorMode {
    [DllImport("kernel32.dll")] public static extern uint GetErrorMode();
    [DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode);
}
"@
    }
    [void][NativeErrorMode]::SetErrorMode(([NativeErrorMode]::GetErrorMode() -bor 3))
}
