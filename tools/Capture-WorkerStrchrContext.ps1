[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateRange(1, 2147483647)]
    [int]$ProcessId,
    [Parameter(Mandatory = $true)]
    [string]$OutputPath,
    [ValidateRange(16, 1024)]
    [int]$BytesAroundRcx = 256
)

$ErrorActionPreference = 'Stop'
$proc = Get-Process -Id $ProcessId -ErrorAction Stop
$ucrt = $proc.Modules | Where-Object { $_.ModuleName -ieq 'ucrtbase.dll' } | Select-Object -First 1
if (-not $ucrt) { throw "ucrtbase.dll is not loaded in PID $ProcessId" }

if (-not ('SbThreadContextProbe' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class SbThreadContextProbe {
    [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenThread(uint access, bool inherit, uint id);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern uint SuspendThread(IntPtr thread);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern uint ResumeThread(IntPtr thread);
    [DllImport("kernel32.dll", EntryPoint="GetThreadContext", SetLastError=true)] public static extern bool GetThreadContext(IntPtr thread, IntPtr context);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool ReadProcessMemory(IntPtr process, IntPtr address, byte[] buffer, UIntPtr size, out UIntPtr read);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);

    public static byte[] Read(IntPtr process, ulong address, int count, out int read, out int error) {
        byte[] data = new byte[count]; UIntPtr got;
        bool ok = ReadProcessMemory(process, new IntPtr(unchecked((long)address)), data, (UIntPtr)count, out got);
        read = unchecked((int)got.ToUInt64()); error = ok ? 0 : Marshal.GetLastWin32Error();
        if (read != data.Length) Array.Resize(ref data, Math.Max(0, read));
        return data;
    }
    public static ulong ReadU64(IntPtr context, int offset) { return unchecked((ulong)Marshal.ReadInt64(context, offset)); }
}
'@
}

$full = [IO.Path]::GetFullPath($OutputPath)
$parent = Split-Path -Parent $full
if (-not (Test-Path -LiteralPath $parent -PathType Container)) { throw "Output directory not found: $parent" }
if (Test-Path -LiteralPath $full) { throw "Refusing to overwrite existing file: $full" }
$process = [Diagnostics.Process]::GetProcessById($ProcessId)
$start = [long]$ucrt.BaseAddress.ToInt64()
$end = $start + [long]$ucrt.ModuleMemorySize
$rows = [Collections.Generic.List[string]]::new()
$rows.Add("utc=$([DateTime]::UtcNow.ToString('o')) pid=$ProcessId ucrtbase=0x$('{0:X}' -f $start) size=0x$('{0:X}' -f $ucrt.ModuleMemorySize) cap=$BytesAroundRcx")
$rows.Add('Note: each thread is suspended only while its AMD64 context and bounded RCX window are copied, then resumed immediately.')

foreach ($thread in $proc.Threads) {
    $handle = [SbThreadContextProbe]::OpenThread(0x0002 -bor 0x0008, $false, [uint32]$thread.Id)
    if ($handle -eq [IntPtr]::Zero) { $rows.Add("tid=$($thread.Id) open_error=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())"); continue }
    $suspended = $false
    try {
        $prior = [SbThreadContextProbe]::SuspendThread($handle)
        if ($prior -eq [uint32]::MaxValue) { $rows.Add("tid=$($thread.Id) suspend_error=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())"); continue }
        $suspended = $true
        # CONTEXT is required to be 16-byte aligned on AMD64. Use unmanaged
        # storage so the API receives an aligned buffer rather than a managed
        # struct marshalled through a temporary.
        $ctxMemory = [Runtime.InteropServices.Marshal]::AllocHGlobal(1232)
        try {
            [Runtime.InteropServices.Marshal]::Copy([byte[]]::new(1232), 0, $ctxMemory, 1232)
            [Runtime.InteropServices.Marshal]::WriteInt32($ctxMemory, 48, 0x00100003)
            if (-not [SbThreadContextProbe]::GetThreadContext($handle, $ctxMemory)) {
                $rows.Add("tid=$($thread.Id) prior_suspend=$prior context_error=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())")
                continue
            }
            $rip = [SbThreadContextProbe]::ReadU64($ctxMemory, 248)
            $rcx = [SbThreadContextProbe]::ReadU64($ctxMemory, 128)
            $rdx = [SbThreadContextProbe]::ReadU64($ctxMemory, 136)
            $rax = [SbThreadContextProbe]::ReadU64($ctxMemory, 120)
            $rsp = [SbThreadContextProbe]::ReadU64($ctxMemory, 152)
        }
        finally { [Runtime.InteropServices.Marshal]::FreeHGlobal($ctxMemory) }
        $module = $proc.Modules | Where-Object {
            $base = [long]$_.BaseAddress.ToInt64()
            $rip -ge [ulong]$base -and $rip -lt [ulong]($base + [long]$_.ModuleMemorySize)
        } | Select-Object -First 1
        $moduleName = if ($module) { $module.ModuleName } else { '<outside-modules>' }
        $moduleOffset = if ($module) { $rip - [ulong]$module.BaseAddress.ToInt64() } else { 0 }
        $row = 'tid={0} prior_suspend={1} rip=0x{2:X16} module={3}+0x{4:X} rcx=0x{5:X16} rdx=0x{6:X16} rax=0x{7:X16} rsp=0x{8:X16}' -f $thread.Id,$prior,$rip,$moduleName,$moduleOffset,$rcx,$rdx,$rax,$rsp
        if ($rip -ge [ulong]$start -and $rip -lt [ulong]$end) {
            $memRead = 0; $memError = 0
            $memory = [SbThreadContextProbe]::Read($process.Handle, $rcx, $BytesAroundRcx, [ref]$memRead, [ref]$memError)
            $hex = [Convert]::ToHexString($memory)
            $ascii = [Text.Encoding]::ASCII.GetString($memory).Replace("`0", '<NUL>').Replace("`r", '<CR>').Replace("`n", '<LF>')
            $row += ' rcx_read={0} read_error={1} rcx_ascii="{2}" rcx_hex={3}' -f $memRead,$memError,$ascii,$hex
        }
        $rows.Add($row)
    }
    finally {
        if ($suspended) { [void][SbThreadContextProbe]::ResumeThread($handle) }
        [void][SbThreadContextProbe]::CloseHandle($handle)
    }
}
$rows.Add("context_rows=$($rows.Count - 2)")
$rows | Set-Content -LiteralPath $full -Encoding UTF8
Get-Item -LiteralPath $full | Select-Object FullName,Length,LastWriteTime
