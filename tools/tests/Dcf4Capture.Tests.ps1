$ErrorActionPreference = 'Stop'
$tokens = $null
$errors = $null
$path = Join-Path $PSScriptRoot '../Capture-ProducerTraceRuntimeState.ps1'
$ast = [System.Management.Automation.Language.Parser]::ParseFile($path, [ref]$tokens, [ref]$errors)
if ($errors) { throw ($errors | Out-String) }

# Exercise the collector without running the capture script or opening a process.
foreach ($name in 'Get-Dcf4State', 'Get-TitleRouteState') {
    $collector = $ast.Find({
        param($node)
        $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and
            $node.Name -eq $name
    }, $true)
    . ([scriptblock]::Create($collector.Extent.Text))
}

$symbols = @{
    g_xbox_mem_offset = 1; g_nv2a_memory = 2; g_contig_memory = 3; g_nv2a = 4
    s_dma_walk_enabled = 5; s_dma_get = 6; s_dma_published = 7; s_dma_pending_left = 8
    s_pb_packet_header_va = 9; s_pb_parameter_va = 10; s_pb_current_method = 11
    '?put_lo@?O@??nv2a_ack_thread@@9@9' = 12
    '?put_hi@?O@??nv2a_ack_thread@@9@9' = 13
}
$script:core = 0x30000000
$script:put = 0x400
$script:get = 0x404
$script:device = 0x21B790
function Read-U64([uint64]$rva) { @(0, 0x10000, 0x10000000, 0x20000000, $script:core)[$rva] }
function Read-I32([uint64]$rva) {
    @(0, 0, 0, 0, 0, 1, -1, 0x400, 2, -2147482628, -2147482624, 0x100, 0x24, 0x400)[$rva]
}
function Read-RemoteAddress([uint64]$address, [int]$length) {
    $bytes = [byte[]]::new($length)
    $words = switch ($address) {
        0x22AFE0 { @{0 = $script:device} }
        0x22B790 { @{0x24 = 0x80000020L; 0x28 = 0x80000408L; 0x2C10 = 2; 0x2128 = 102; 0x2564 = 0x40000; 0x2568 = 1} }
        0x10800040 { @{0 = $script:put; 4 = $script:get} }
        0x200003E0 { @{0 = 0x40100; 4 = 5} }
        0x200003E4 { @{0 = 5} }
        0x20003000 { @{0 = 0x1234} }
        0x26D1E8 { @{0 = 0x210000} }
        0x30010538 { @{0 = 0x100000; 4 = 0xFFFFFFFFL} }
        0x30010960 { @{0 = 1} }
        0x30012150 { @{0 = 0x100; 0x10 = 5; 0x70 = 1} }
        0x6815D0 { @{0 = 0xABCDE123L; 8 = 0x001CF258} }
        0x697484 { @{0 = 1} }
        0x67658C { @{0 = 2} }
        0x4C0158 { [BitConverter]::GetBytes([uint16]1).CopyTo($bytes, 0); @{} }
        0x4BFC00 { [BitConverter]::GetBytes([uint16]4).CopyTo($bytes, 0); @{} }
        default { throw "Unexpected read at $address of $length bytes." }
    }
    foreach ($key in $words.Keys) { [BitConverter]::GetBytes([uint32]$words[$key]).CopyTo($bytes, $key) }
    return ,$bytes
}

$state = Get-Dcf4State
if ($state.event_guest_va -ne 0x21DCF4 -or $state.event_signal -ne 1 -or
    $state.target -ne 102 -or $state.semaphore_at_80003000 -ne 0x1234) { throw 'Guest state decode failed.' }
if ($state.dma_put -ne 0x400 -or $state.dma_get -ne 0x404 -or
    $state.ring_windows_near_current_cursors.Count -ne 2 -or
    $state.ring_windows_near_current_cursors[0].words[1] -ne 5 -or
    $state.scanner_get_bits -ne '0xFFFFFFFF') { throw 'DMA state decode failed.' }
if ($state.executor_header_guest_va -ne '0x800003FC' -or
    $state.executor_parameter_guest_va -ne '0x80000400' -or
    $state.executor_method -ne '0x0100') { throw 'Executor entry decode failed.' }
if ($state.guest_ring_start_va -ne '0x80000020' -or $state.guest_ring_end_va -ne '0x80000408' -or
    $state.ack_ring_low -ne '0x00000024' -or $state.ack_ring_high -ne '0x00000400') {
    throw 'Guest and acknowledgement ring bounds were not distinguished.'
}
if ($state.model_pgraph.pending_irq -ne 0x100000 -or $state.model_pgraph.nsource -ne 1 -or
    $state.model_pgraph.trapped_data -ne 5 -or $state.model_pgraph.fifo -ne 1) {
    throw 'Register model state decode failed.'
}

$script:get = $script:put
if ((Get-Dcf4State).ring_windows_near_current_cursors.Count -ne 1) { throw 'Equal cursors were not deduplicated.' }
$script:put = 0x03FFFFE4
$script:get = 3
if ((Get-Dcf4State).ring_windows_near_current_cursors.Count) { throw 'Invalid cursors should have been skipped.' }
$script:core = 0
if ($null -ne (Get-Dcf4State).model_pgraph) { throw 'Missing model pointer was not reported as unavailable.' }
$script:device = 0
try {
    Get-Dcf4State
    throw 'Invalid device was accepted.'
} catch {
    if ($_.Exception.Message -notlike 'Unexpected c95 DCF4 device address*') { throw }
}
$title = Get-TitleRouteState
if ($title.route_slot -ne '0x001CF258' -or $title.route_flags -ne 0xE123 -or
    $title.input_gate -ne 1 -or $title.input_latch -ne 2 -or
    $title.input_raw -ne 1 -or $title.input_snapshot -ne 4) {
    throw 'Title route state decode failed.'
}
'DCF4 and title snapshot: ten checks passed.'
