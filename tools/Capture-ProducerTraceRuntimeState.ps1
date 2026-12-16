[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [int]$ProcessId,
    [Parameter(Mandatory = $true)] [string]$ExpectedExecutable,
    [Parameter(Mandatory = $true)] [string]$MapPath,
    [Parameter(Mandatory = $true)] [string]$OutputPath,
    [Alias('R794BinkThreadId')]
    [ValidateRange(1, 2147483647)] [int]$BinkLoopThreadId,
    [switch]$CaptureGuestCriticalSections,
    [switch]$CaptureDcf4State,
    [switch]$CaptureThreadDump
)

$ErrorActionPreference = 'Stop'
$expected = [IO.Path]::GetFullPath($ExpectedExecutable)
$output = [IO.Path]::GetFullPath($OutputPath)
if (Test-Path -LiteralPath $output) { throw "Refusing to overwrite existing evidence: $output" }
$map = (Resolve-Path -LiteralPath $MapPath).Path
$processInfo = Get-CimInstance Win32_Process -Filter "ProcessId=$ProcessId"
if (-not $processInfo -or -not [string]::Equals(
        [IO.Path]::GetFullPath($processInfo.ExecutablePath), $expected,
        [StringComparison]::OrdinalIgnoreCase)) {
    throw "PID $ProcessId does not match the expected diagnostic executable."
}
$process = Get-Process -Id $ProcessId -ErrorAction Stop
$module = $process.Modules | Where-Object {
    [string]::Equals([IO.Path]::GetFullPath($_.FileName), $expected,
        [StringComparison]::OrdinalIgnoreCase)
} | Select-Object -First 1
if (-not $module) { throw 'The expected executable module is not loaded in this process.' }
$base = [uint64]$module.BaseAddress.ToInt64()
$preferredBase = [uint64]0x140000000
$dcf4Symbols = @{
    g_xbox_mem_offset = 'xbox_kernel:xbox_memory_layout.obj'
    g_nv2a_memory = 'xbox_kernel:xbox_memory_layout.obj'
    g_contig_memory = 'xbox_kernel:xbox_memory_layout.obj'
    g_nv2a = 'xbox_nv2a:nv2a_core.obj'
    s_dma_walk_enabled = 'xbox_kernel:nv2a_pb_scan.obj'
    s_dma_get = 'xbox_kernel:nv2a_pb_scan.obj'
    s_dma_published = 'xbox_kernel:nv2a_pb_scan.obj'
    s_dma_pending_left = 'xbox_kernel:nv2a_pb_scan.obj'
    s_pb_packet_header_va = 'xbox_kernel:nv2a_pb_exec.obj'
    s_pb_parameter_va = 'xbox_kernel:nv2a_pb_exec.obj'
    s_pb_current_method = 'xbox_kernel:nv2a_pb_exec.obj'
    '?put_lo@?O@??nv2a_ack_thread@@9@9' = 'xbox_kernel:xbox_memory_layout.obj'
    '?put_hi@?O@??nv2a_ack_thread@@9@9' = 'xbox_kernel:xbox_memory_layout.obj'
}
if ($CaptureDcf4State) {
    if (-not $CaptureThreadDump) { throw 'DCF4 capture requires the two samples to bracket a thread dump.' }
    if ((Get-FileHash -LiteralPath $expected).Hash -ne '4FE73CB6AD9F61EEAFD84C4D3C2098FE8E2A575C3766F44ED3FFC69D29057708' -or
        (Get-FileHash -LiteralPath $map).Hash -ne 'AEE77D64FB8C1D856D9DFDAC573A879FF24723CC2CD0AE705F37F994E6C438D5') {
        throw 'DCF4 capture requires the exact retained c95 EXE and MAP.'
    }
}
if ($BinkLoopThreadId -or $CaptureGuestCriticalSections) {
    $validatedBundles = @{
        '277261FD2335906CF9CF0F370996814A99454A9E57B0B7795F687DE064F5916E' = @{ Map = '20ADAFD639125EDA51B2404449F914405D9DB19568C04CBBC874D57D7FE42605'; Esp = 0x10274; GuestCs = $false }
        'D5BA5C7ABDDEC86F3E2841CB159B98AE3CAE6C856E34A724336C253D49BFFE68' = @{ Map = 'A62B1918F4161F59DC622F3B6A8BBD8881A1DD0A126F912A32006C953ADD8083'; Esp = 0x10274; GuestCs = $false }
        'EAC9395BC83AEAA19C1D818B72C4C5D1D7D9F0C23AA52C679CAE54CA2EA46D82' = @{ Map = 'B6230A3216FEBB66267B07C5CE29DAFFC9DA189D0E1527BBD91C15DFEBED6F1E'; Esp = 0x10274; GuestCs = $true }
        '3E2F1F46736C93A6D787095129DEB8CD72B6FDAE67C1439C03EBC79A823E48F3' = @{ Map = '25963ECAC3CF036093B1C681CC9BA3CA8378EADF5619C2A62642D48926DA5118'; Esp = 0x10274; GuestCs = $true }
        '5AE50AFB22A287EC19406B4AF1F02F45F2F6010D39F3ABCD9261C6BD2B0CCEBD' = @{ Map = '59DD8C17CE45C3219BA9E33C66C45134174E39D4536A9D3FC7CE7A299073F77B'; Esp = 0x10274; GuestCs = $true }
        'F5458C29705A5B43E87500730590CE5F3653DF930F2910140009574E43073E36' = @{ Map = 'E9257F95DC241A8C5A8345E5613902D4C5A47B58F1F7263678C5ED715D375A72'; Esp = 0x10284; GuestCs = $true }
        '55EBC95B16A989EBF4ADA444F83D7C2DDA10AD692FC85E821FEB08979A241617' = @{ Map = '790099EEEAEC71574AC2FBBCFAFB403B566301DE18B10F12702649B362B637AD'; Esp = 0x10284; GuestCs = $true }
        '75933F03688C235465B9BF6E9D58D41F5D076B4C6C6EC489BF986D4EC7CAD1DF' = @{ Map = 'DA5D58DD0E7D8D429D58890BEBC8B6C9D8C821D8EC0A3B88F0DFA957D4856634'; Esp = 0x10294; GuestCs = $true }
        '570EB9E2277FAEA5C51B0E836D4F74E5B6604207FCD444DE015DD3557D867AA9' = @{ Map = '47753A49D2439B0054DB7D54879C8A06AC6541FC2EECBFA53284F16C91595952'; Esp = 0x10294; GuestCs = $true }
        'B36C8579B2181662EF8D639DA63FB550F106092923386DCAA18FA854BA13C18B' = @{ Map = '5A19C601751F58F20C04D0480E029A459CF68BBE3E20451E7F419BB17AF9D047'; Esp = 0x10294; GuestCs = $true }
        '1BED7F962680A86559CB5738DC1097D5553649F9D9C6F92610DFA992A9B7D8CC' = @{ Map = '5D672860163C98400404C645C187AEBC03E234A612BFD9F4374520A08CFC9484'; Esp = 0; GuestCs = $true }
    }
    $executableHash = (Get-FileHash -LiteralPath $expected).Hash
    $layout = $validatedBundles[$executableHash]
    if (-not $layout -or (Get-FileHash -LiteralPath $map).Hash -ne $layout.Map) {
        throw 'The requested register and slot layouts require a hash-verified EXE and MAP pair.'
    }
    if ($CaptureGuestCriticalSections -and -not $layout.GuestCs) {
        throw 'The guest critical-section slot layout has not been verified for this exact bundle.'
    }
    if ($BinkLoopThreadId -and -not $layout.Esp) {
        throw 'The BINK row offset has not been verified in this exact instrumented bundle.'
    }
    $binkGuestEspOffset = $layout.Esp
}

$symbols = @{}
foreach ($line in [IO.File]::ReadLines($map)) {
    if ($line -match '^\s+(?<section>\S+)\s+(?<name>\S+)\s+(?<va>[0-9A-Fa-f]{16})\s+(?<object>\S+)') {
        $objectName = $Matches.object
        if ($CaptureDcf4State -and $dcf4Symbols[$Matches.name] -eq $objectName) {
            $symbols[$Matches.name] = [uint64]([Convert]::ToUInt64($Matches.va, 16) - $preferredBase)
        }
        if ($BinkLoopThreadId -and $Matches.name -eq 'sub_00245430') {
            $symbols['sub_00245430'] = [uint64]([Convert]::ToUInt64($Matches.va, 16) - $preferredBase)
        }
        if (($BinkLoopThreadId -or $CaptureGuestCriticalSections) -and
                $Matches.name -eq 'g_xbox_mem_offset' -and
                $objectName -eq 'xbox_kernel:xbox_memory_layout.obj') {
            $symbols['g_xbox_mem_offset'] = [uint64]([Convert]::ToUInt64($Matches.va, 16) - $preferredBase)
        }
        if ($objectName -notlike 'xbox_kernel:kernel_*.obj') { continue }
        $name = $Matches.name
        if ($name -in @('s_dispatch_gate', 's_dispatch_gate_on', 's_dispatch_gate_trace_on',
                's_dispatch_gate_owner_tid', 's_dispatch_gate_owner_since_ms', 's_lock',
                's_owner_tid', 's_waiting', 's_next_ticket', 's_head', 's_free',
                's_granted', 's_acquire_traces', 's_on', 's_suspend_tid',
                's_suspend_requested', 's_suspend_parked', 's_kernel_windows') -or
                ($name -eq 'g_dpc_lock' -and $objectName -eq 'xbox_kernel:kernel_bridge.obj') -or
                ($CaptureGuestCriticalSections -and $name -eq 'g_cs_table' -and
                 $objectName -eq 'xbox_kernel:kernel_rtl.obj')) {
            if (-not $symbols.ContainsKey($name) -or $objectName -eq 'xbox_kernel:kernel_guest_cpu.obj') {
                $symbols[$name] = [uint64]([Convert]::ToUInt64($Matches.va, 16) - $preferredBase)
            }
        }
    }
}
if ($CaptureDcf4State) {
    foreach ($name in $dcf4Symbols.Keys) {
        if (-not $symbols.ContainsKey($name)) { throw "Required DCF4 capture symbol missing from map: $name" }
    }
}
if (($BinkLoopThreadId -or $CaptureGuestCriticalSections) -and
        -not $symbols.ContainsKey('g_xbox_mem_offset')) {
    throw 'Required capture symbol missing from map: g_xbox_mem_offset'
}
if ($CaptureGuestCriticalSections -and -not $symbols.ContainsKey('g_cs_table')) {
    throw 'Required capture symbol missing from map: g_cs_table'
}
if ($BinkLoopThreadId -and -not $symbols.ContainsKey('sub_00245430')) {
    throw 'Required capture symbol missing from map: sub_00245430'
}
foreach ($required in @('s_dispatch_gate', 's_dispatch_gate_on', 's_dispatch_gate_trace_on',
        's_dispatch_gate_owner_tid', 's_dispatch_gate_owner_since_ms', 's_lock',
        's_owner_tid', 's_waiting', 's_next_ticket', 's_head', 's_free', 's_granted',
        's_acquire_traces', 's_on')) {
    if (-not $symbols.ContainsKey($required)) { throw "Required symbol missing from map: $required" }
}

if (-not ('ProducerTraceLiveRead' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class ProducerTraceLiveRead {
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32.dll", SetLastError=true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool ReadProcessMemory(IntPtr process, IntPtr address,
        byte[] buffer, UIntPtr size, out UIntPtr read);
    [DllImport("kernel32.dll", SetLastError=true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern IntPtr OpenThread(uint access, bool inherit, uint tid);
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern uint SuspendThread(IntPtr thread);
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern uint ResumeThread(IntPtr thread);
    [DllImport("kernel32.dll", SetLastError=true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetThreadContext(IntPtr thread, IntPtr context);

    public static long[] ReadIntegerContext(IntPtr thread) {
        IntPtr storage = Marshal.AllocHGlobal(1232 + 15);
        try {
            IntPtr context = new IntPtr((storage.ToInt64() + 15) & ~15L);
            Marshal.Copy(new byte[1232], 0, context, 1232);
            Marshal.WriteInt32(context, 48, 0x00100003);
            if (!GetThreadContext(thread, context))
                throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            return new long[] {
                Marshal.ReadInt64(context, 248), // RIP
                Marshal.ReadInt64(context, 144), // RBX
                Marshal.ReadInt64(context, 176)  // RDI
            };
        } finally {
            Marshal.FreeHGlobal(storage);
        }
    }
}
"@
}

$handle = [ProducerTraceLiveRead]::OpenProcess(0x1010, $false, [uint32]$ProcessId)
if ($handle -eq [IntPtr]::Zero) {
    throw "OpenProcess failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
}
function Read-RemoteAddress([uint64]$address, [int]$length) {
    $bytes = [byte[]]::new($length)
    $read = [UIntPtr]::Zero
    $ok = [ProducerTraceLiveRead]::ReadProcessMemory(
        $handle, [IntPtr]([long]$address), $bytes, [UIntPtr]::new([uint64]$length), [ref]$read)
    if (-not $ok -or $read.ToUInt64() -ne [uint64]$length) {
        throw "ReadProcessMemory failed at address 0x$('{0:X}' -f $address): $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    return ,$bytes
}
function Read-RemoteBytes([uint64]$rva, [int]$length) {
    Read-RemoteAddress ($base + $rva) $length
}
function Read-I32([uint64]$rva) {
    [BitConverter]::ToInt32((Read-RemoteBytes $rva 4), 0)
}
function Read-U64([uint64]$rva) {
    [BitConverter]::ToUInt64((Read-RemoteBytes $rva 8), 0)
}
function Get-CriticalSection([uint64]$rva) {
    [pscustomobject]@{
        lock_count = Read-I32 ($rva + 8)
        recursion = Read-I32 ($rva + 12)
        owning_thread_handle = ('0x{0:X}' -f (Read-U64 ($rva + 16)))
    }
}
function Get-GuestCriticalSections {
    $virtualBase = Read-U64 $symbols['g_xbox_mem_offset']
    $tableRva = $symbols['g_cs_table']
    # c10 XBOX_CS_SLOT: 64 bytes. Key at 0, CRITICAL_SECTION at 8, then
    # guest caller, tracked owner TID and nesting depth at 48, 52 and 56.
    $bytes = Read-RemoteBytes $tableRva (4096 * 64)
    $owned = [Collections.Generic.List[object]]::new()
    $total = 0
    for ($index = 0; $index -lt $bytes.Length; $index += 64) {
        $key = [BitConverter]::ToUInt64($bytes, $index)
        $owner = [BitConverter]::ToUInt64($bytes, $index + 24)
        if (-not $key -or -not $owner) { continue }
        $total++
        if ($owned.Count -ge 64) { continue }
        $owned.Add([pscustomobject]@{
            guest_va = ('0x{0:X8}' -f ($key - $virtualBase))
            host_lock = ('0x{0:X}' -f ($base + $tableRva + $index + 8))
            native_owner_tid = $owner
            native_depth = [BitConverter]::ToInt32($bytes, $index + 20)
            guest_owner_site = ('0x{0:X8}' -f [BitConverter]::ToUInt32($bytes, $index + 48))
            tracked_owner_tid = [BitConverter]::ToUInt32($bytes, $index + 52)
            tracked_depth = [BitConverter]::ToInt32($bytes, $index + 56)
        })
    }
    [pscustomobject]@{ total = $total; dropped = $total - $owned.Count; owned = @($owned) }
}

function Get-DeferredGuestSuspends {
    $node = Read-U64 $symbols['s_kernel_windows']
    $rows = [Collections.Generic.List[object]]::new()
    $count = 0
    $readError = $null
    while ($node -and $count -lt 64) {
        try {
            $entry = Read-RemoteAddress $node 16
        } catch {
            $readError = $_.Exception.Message
            break
        }
        $tid = [BitConverter]::ToUInt32($entry, 8)
        $suspendCount = [BitConverter]::ToUInt32($entry, 12)
        if ($tid -and $suspendCount) {
            $rows.Add([pscustomobject]@{ tid = $tid; suspend_count = $suspendCount })
        }
        $node = [BitConverter]::ToUInt64($entry, 0)
        $count++
    }
    [pscustomobject]@{ scanned = $count; incomplete = [bool]$node; error = $readError; suspended = @($rows) }
}

function Get-Dcf4State {
    $guestBase = Read-U64 $symbols['g_xbox_mem_offset']
    $nv2a = Read-U64 $symbols['g_nv2a_memory']
    $contig = Read-U64 $symbols['g_contig_memory']
    if (-not $nv2a -or -not $contig) { throw 'The NV2A aperture or contiguous guest RAM is unavailable.' }

    $device = [BitConverter]::ToUInt32((Read-RemoteAddress ($guestBase + 0x21AFE0) 4), 0)
    if ($device -ne 0x21B790) { throw "Unexpected c95 DCF4 device address: $device" }
    $state = Read-RemoteAddress ($guestBase + $device) 0x2C14
    $frame = [BitConverter]::ToUInt32($state, 0x2C10)
    $dma = Read-RemoteAddress ($nv2a + 0x800040) 8
    $put = [BitConverter]::ToUInt32($dma, 0)
    $get = [BitConverter]::ToUInt32($dma, 4)
    $windows = @(
        foreach ($cursor in @($put, $get) | Select-Object -Unique) {
            if ($cursor -lt 32 -or $cursor -gt 0x03FFFFE0 -or ($cursor % 4)) { continue }
            $start = $cursor - 32
            $bytes = Read-RemoteAddress ($contig + $start) 64
            [ordered]@{
                cursor = $cursor
                physical_start = $start
                words = @(for ($index = 0; $index -lt 64; $index += 4) {
                    [BitConverter]::ToUInt32($bytes, $index)
                })
            }
        }
    )
    # The c95 register model stores its own state. The offsets below were
    # verified in that image's nv2a_pgraph_notify and pgraph_read. PGRAPH and
    # PFB aperture pages are NOACCESS during gameplay, unlike USER DMA.
    $core = Read-U64 $symbols['g_nv2a']
    $corePgraph = if ($core) {
        $irq = Read-RemoteAddress ($core + 0x10538) 8
        $trap = Read-RemoteAddress ($core + 0x12150) 0x74
        [ordered]@{
            pending_irq = [BitConverter]::ToUInt32($irq, 0)
            enabled_irq = [BitConverter]::ToUInt32($irq, 4)
            nsource = [BitConverter]::ToUInt32((Read-RemoteAddress ($core + 0x10960) 4), 0)
            trapped_addr = [BitConverter]::ToUInt32($trap, 0)
            trapped_data = [BitConverter]::ToUInt32($trap, 0x10)
            fifo = [BitConverter]::ToUInt32($trap, 0x70)
        }
    }
    [pscustomobject]@{
        event_guest_va = $device + 0x2564
        event_header = [BitConverter]::ToUInt32($state, 0x2564)
        event_signal = [BitConverter]::ToUInt32($state, 0x2568)
        frame_seq = $frame
        counter = [BitConverter]::ToUInt32($state, 0x30)
        target = if ($frame) { [BitConverter]::ToUInt32($state, (0x2124 + ((($frame - 1) -band 1) * 4))) }
        semaphore_at_80003000 = [BitConverter]::ToUInt32((Read-RemoteAddress ($contig + 0x3000) 4), 0)
        publish_callback = [BitConverter]::ToUInt32($state, 0x21AC)
        publish_cursor = [BitConverter]::ToUInt32($state, 0x21B0)
        guest_ring_start_va = ('0x{0:X8}' -f [BitConverter]::ToUInt32($state, 0x24))
        guest_ring_end_va = ('0x{0:X8}' -f [BitConverter]::ToUInt32($state, 0x28))
        ack_ring_low = ('0x{0:X8}' -f (Read-I32 $symbols['?put_lo@?O@??nv2a_ack_thread@@9@9']))
        ack_ring_high = ('0x{0:X8}' -f (Read-I32 $symbols['?put_hi@?O@??nv2a_ack_thread@@9@9']))
        signal_callback = [BitConverter]::ToUInt32((Read-RemoteAddress ($guestBase + 0x25D1E8) 4), 0)
        dma_put = $put
        dma_get = $get
        dma_walk_enabled = Read-I32 $symbols['s_dma_walk_enabled']
        scanner_get_bits = ('0x{0:X8}' -f (Read-I32 $symbols['s_dma_get']))
        scanner_published_bits = ('0x{0:X8}' -f (Read-I32 $symbols['s_dma_published']))
        scanner_pending_words = Read-I32 $symbols['s_dma_pending_left']
        executor_header_guest_va = ('0x{0:X8}' -f (Read-I32 $symbols['s_pb_packet_header_va']))
        executor_parameter_guest_va = ('0x{0:X8}' -f (Read-I32 $symbols['s_pb_parameter_va']))
        executor_method = ('0x{0:X4}' -f (Read-I32 $symbols['s_pb_current_method']))
        ring_windows_near_current_cursors = $windows
        model_pgraph = $corePgraph
    }
}

function Get-TitleRouteState {
    $guestBase = Read-U64 $symbols['g_xbox_mem_offset']
    # The title callback passes the route slot to sub_000C35A0 at 0x000E082C.
    # These values describe the sampled state and do not record an input edge.
    $route = Read-RemoteAddress ($guestBase + 0x6715D0) 12
    [pscustomobject]@{
        route_flags = [BitConverter]::ToUInt16($route, 0)
        route_slot = ('0x{0:X8}' -f [BitConverter]::ToUInt32($route, 8))
        input_gate = [BitConverter]::ToUInt32((Read-RemoteAddress ($guestBase + 0x687484) 4), 0)
        input_latch = [BitConverter]::ToUInt32((Read-RemoteAddress ($guestBase + 0x66658C) 4), 0)
        input_raw = [BitConverter]::ToUInt16((Read-RemoteAddress ($guestBase + 0x4B0158) 2), 0)
        input_snapshot = [BitConverter]::ToUInt16((Read-RemoteAddress ($guestBase + 0x4AFC00) 2), 0)
    }
}

function Get-Sample([string]$phase) {
    $gate = Get-CriticalSection $symbols['s_dispatch_gate']
    $cpuLock = Get-CriticalSection $symbols['s_lock']
    $dpcLock = if ($symbols.ContainsKey('g_dpc_lock')) {
        Get-CriticalSection $symbols['g_dpc_lock']
    }
    $suspend = if ($symbols.ContainsKey('s_suspend_tid') -and
            $symbols.ContainsKey('s_suspend_requested') -and
            $symbols.ContainsKey('s_suspend_parked')) {
        [pscustomobject]@{
            target_tid = Read-I32 $symbols['s_suspend_tid']
            requested = Read-I32 $symbols['s_suspend_requested']
            parked = Read-I32 $symbols['s_suspend_parked']
        }
    }
    $traces = [Collections.Generic.List[object]]::new()
    for ($i = 0; $i -lt 16; $i++) {
        $offset = $symbols['s_acquire_traces'] + [uint64]($i * 72)
        $tid = Read-I32 $offset
        if ($tid -le 0) { continue }
        $traces.Add([pscustomobject]@{
            tid = $tid
            phase = Read-I32 ($offset + 4)
            ticket = Read-I32 ($offset + 12)
            head = Read-I32 ($offset + 16)
            waiting = Read-I32 ($offset + 20)
            cpu_free = Read-I32 ($offset + 24)
            granted = Read-I32 ($offset + 28)
            owner_tid = Read-I32 ($offset + 32)
            suspend_tid = Read-I32 ($offset + 36)
            suspend_requested = Read-I32 ($offset + 40)
            suspend_parked = Read-I32 ($offset + 44)
            guest_esp = ('0x{0:X8}' -f (Read-I32 ($offset + 48)))
            guest_ebp = ('0x{0:X8}' -f (Read-I32 ($offset + 52)))
            last_kernel_caller = ('0x{0:X8}' -f (Read-I32 ($offset + 56)))
            phase_started_ms = Read-U64 ($offset + 64)
        })
    }
    [pscustomobject]@{
        utc = [DateTime]::UtcNow.ToString('o')
        phase = $phase
        pid = $ProcessId
        module_base = ('0x{0:X}' -f $base)
        guest_cpu_on = (Read-I32 $symbols['s_on'])
        dispatch_gate_on = (Read-I32 $symbols['s_dispatch_gate_on'])
        dispatch_gate_trace_on = (Read-I32 $symbols['s_dispatch_gate_trace_on'])
        dispatch_gate_tracked_owner_tid = (Read-I32 $symbols['s_dispatch_gate_owner_tid'])
        dispatch_gate_owner_since_ms = (Read-U64 $symbols['s_dispatch_gate_owner_since_ms'])
        dispatch_gate_critical_section = $gate
        dpc_queue_critical_section = $dpcLock
        guest_critical_sections = if ($CaptureGuestCriticalSections) { Get-GuestCriticalSections }
        guest_cpu_owner_tid = (Read-I32 $symbols['s_owner_tid'])
        guest_cpu_waiting = (Read-I32 $symbols['s_waiting'])
        guest_cpu_next_ticket = (Read-I32 $symbols['s_next_ticket'])
        guest_cpu_head = (Read-I32 $symbols['s_head'])
        guest_cpu_free = (Read-I32 $symbols['s_free'])
        guest_cpu_granted = (Read-I32 $symbols['s_granted'])
        guest_cpu_critical_section = $cpuLock
        guest_cpu_suspend = $suspend
        deferred_guest_suspends = if ($CaptureGuestCriticalSections -and
                $symbols.ContainsKey('s_kernel_windows')) {
            Get-DeferredGuestSuspends
        }
        acquire_traces = @($traces)
        dcf4_state = if ($CaptureDcf4State) {
            try { Get-Dcf4State } catch { [pscustomobject]@{ error = $_.Exception.Message } }
        }
        title_route_state = if ($CaptureDcf4State) {
            try { Get-TitleRouteState } catch { [pscustomobject]@{ error = $_.Exception.Message } }
        }
    }
}

function Get-BinkLoopSamples {
    # The validated Windows x64 images use [RBX + RDI] for g_esp here.
    # RDI is the image-specific ESP offset in the TLS block at RBX.
    $virtualBase = Read-U64 $symbols['g_xbox_mem_offset']
    $rowBegin = $symbols['sub_00245430'] + 0x1006
    $rowEnd = $symbols['sub_00245430'] + 0x117B
    if ($BinkLoopThreadId -notin @($process.Threads | ForEach-Object Id)) {
        throw 'BINK thread does not belong to the verified diagnostic process.'
    }
    $thread = [ProducerTraceLiveRead]::OpenThread(0x004A, $false, [uint32]$BinkLoopThreadId)
    if ($thread -eq [IntPtr]::Zero) {
        throw "OpenThread failed for BINK thread ${BinkLoopThreadId}: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    try {
        for ($i = 0; $i -lt 12; $i++) {
            $prior = [ProducerTraceLiveRead]::SuspendThread($thread)
            if ($prior -eq [uint32]::MaxValue) { throw 'Could not suspend BINK thread for snapshot.' }
            try {
                $context = [ProducerTraceLiveRead]::ReadIntegerContext($thread)
                $rva = $context[0] - [long]$base
                $row = [ordered]@{
                    index = $i
                    utc = [DateTime]::UtcNow.ToString('o')
                    tid = $BinkLoopThreadId
                    rip = ('0x{0:X}' -f $context[0])
                    rva = ('0x{0:X}' -f $rva)
                    rdi = ('0x{0:X}' -f $context[2])
                }
                if ($rva -ge $rowBegin -and $rva -lt $rowEnd -and
                        $context[2] -eq $binkGuestEspOffset) {
                    $guestEsp = [BitConverter]::ToUInt32((Read-RemoteAddress ($context[1] + $context[2]) 4), 0)
                    if ($guestEsp -lt 0x10000 -or $guestEsp -gt 0x03FFFFB4) { throw 'BINK guest ESP lies outside the expected guest RAM.' }
                    $guestFrame = Read-RemoteAddress ($virtualBase + $guestEsp) 0x4C
                    $globals = Read-RemoteAddress ($virtualBase + 0x00A18DC0) 0x20
                    $targets = Read-RemoteAddress ($virtualBase + 0x006ED1A8) 0x34
                    $descriptor = Read-RemoteAddress ($virtualBase + 0x00A1AE60) 0xAC
                    $row.guest_esp = ('0x{0:X8}' -f $guestEsp)
                    $row.row_count = [BitConverter]::ToUInt32($guestFrame, 0x40)
                    $row.row_stride = [BitConverter]::ToUInt32($guestFrame, 0x18)
                    $row.row_cursor_1 = ('0x{0:X8}' -f [BitConverter]::ToUInt32($globals, 0x0C))
                    $row.row_cursor_2 = ('0x{0:X8}' -f [BitConverter]::ToUInt32($globals, 0x1C))
                    $row.targets = @(
                        foreach ($targetOffset in 0, 0x10, 0x28, 0x30) {
                            '0x{0:X8}' -f [BitConverter]::ToUInt32($targets, $targetOffset)
                        }
                    )
                    $row.row_frame_words = @(
                        foreach ($offset in 0x10, 0x14, 0x18, 0x1C, 0x20, 0x28, 0x38, 0x3C, 0x40, 0x44) {
                            '0x{0:X2}=0x{1:X8}' -f $offset, [BitConverter]::ToUInt32($guestFrame, $offset)
                        }
                    )
                    $row.callback_control = @(
                        foreach ($offset in 0x08, 0x20, 0x24, 0x2C) {
                            '0x{0:X8}=0x{1:X8}' -f (0x006ED1A8 + $offset), [BitConverter]::ToUInt32($targets, $offset)
                        }
                    )
                    $row.descriptor_words = @(
                        foreach ($offset in 0x00, 0x08, 0x10, 0x18, 0x74, 0x78, 0x84, 0x88) {
                            '0x{0:X2}=0x{1:X8}' -f $offset, [BitConverter]::ToUInt32($descriptor, $offset)
                        }
                    )
                }
                [pscustomobject]$row
            } finally {
                if ([ProducerTraceLiveRead]::ResumeThread($thread) -eq [uint32]::MaxValue) {
                    throw 'Could not resume BINK thread after snapshot.'
                }
            }
            Start-Sleep -Milliseconds 100
        }
    } finally {
        $null = [ProducerTraceLiveRead]::CloseHandle($thread)
    }
}

try {
    $first = Get-Sample 'before-thread-dump'
    $dumpPath = $null
    if ($CaptureThreadDump) {
        $dumpPath = [IO.Path]::ChangeExtension($output, '.dmp')
        $dumpScript = Join-Path $PSScriptRoot 'Capture-ProducerTraceDump.ps1'
        & $dumpScript -ProcessId $ProcessId -OutputPath $dumpPath | Out-Null
    }
    $second = Get-Sample 'after-thread-dump'
    $result = [ordered]@{
        process_path = $expected
        map_path = $map
        preferred_image_base = ('0x{0:X}' -f $preferredBase)
        diagnostic_thread_dump = $dumpPath
        samples = @($first, $second)
        note = 'Raw process-memory reads of the exact MAP-matched diagnostic globals. The two samples bracket the thread dump; no guest state was written.'
    }
    if ($BinkLoopThreadId) { $result.bink_loop_samples = @(Get-BinkLoopSamples) }
    if ($CaptureDcf4State) {
        $result.dcf4_limits = 'Samples are sequential reads. USER cursors are from the mapped DMA aperture. Executor locations identify the last recorded method entry, without execution history. PGRAPH state comes from the register model. Ring and title fields are final state and do not identify callback branches or transient input edges.'
    }
    $result | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $output -Encoding UTF8
    Get-Item -LiteralPath $output | Select-Object FullName, Length, LastWriteTime
}
finally {
    $null = [ProducerTraceLiveRead]::CloseHandle($handle)
}
