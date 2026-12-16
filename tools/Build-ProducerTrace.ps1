[CmdletBinding()]
param(
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$')]
    [string]$SideBySideName
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'DiagnosticSafety.ps1')
Assert-DiagnosticDiskSpace -WorkspaceRoot (Split-Path -Parent $PSScriptRoot) -ReserveBytes 512MB

$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$buildRoot = Join-Path $projectRoot 'local-tools\steel-battalion-game\build-xpp-seeded'
$isSideBySide = -not [string]::IsNullOrWhiteSpace($SideBySideName)
if ($isSideBySide) {
    $traceDir = Join-Path $buildRoot (Join-Path 'ProducerTrace-Candidates' (Join-Path $SideBySideName 'Release'))
    $traceExe = Join-Path $traceDir 'your_game_recomp_producer_trace.exe'
    if (Test-Path -LiteralPath $traceDir) {
        throw "Side-by-side output already exists; choose a new name so prior candidates are preserved: $traceDir"
    }
}
else {
    $traceDir = Join-Path $buildRoot 'ProducerTrace\Release'
    $traceExe = Join-Path $traceDir 'your_game_recomp_producer_trace.exe'
}
$activeGames = @(Get-Process -ErrorAction SilentlyContinue | Where-Object {
    $_.ProcessName -like 'your_game_recomp*'
})
$blockingGames = @($activeGames | Where-Object {
    if (-not $isSideBySide) { return $true }
    if ([string]::IsNullOrWhiteSpace($_.Path)) { return $true }
    [string]::Equals([IO.Path]::GetFullPath($_.Path), [IO.Path]::GetFullPath($traceExe), [StringComparison]::OrdinalIgnoreCase)
})
if ($blockingGames.Count -gt 0) {
    $ids = ($blockingGames | ForEach-Object { $_.Id }) -join ', '
    if ($isSideBySide) {
        throw "A game process is using the requested candidate output path (PID $ids); this script will not replace it."
    }
    throw "A game process is still open (PID $ids). Close it naturally before replacing the standard diagnostic executable; this script will not stop it. Use -SideBySideName to build an isolated candidate."
}

$projectFile = Join-Path $buildRoot 'your_game_recomp.vcxproj'
$kernelProject = Join-Path $buildRoot 'xboxrecomp\src\kernel\xbox_kernel.vcxproj'
$usbProject = Join-Path $buildRoot 'xboxrecomp\src\usb\xbox_usb.vcxproj'
$apuProject = Join-Path $buildRoot 'xboxrecomp\src\apu\xbox_apu.vcxproj'
$nv2aProject = Join-Path $buildRoot 'xboxrecomp\src\nv2a\xbox_nv2a.vcxproj'
$videoProject = Join-Path $buildRoot 'xboxrecomp\src\video\xbox_video.vcxproj'
$generatedSource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0015.c'
$generatedInputSource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0001.c'
$generatedMenuSource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0004.c'
$generatedLoaderSource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0005.c'
$generatedAudioSource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0016.c'
$generatedFileCopySource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0008.c'
$generatedPreloadSource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0000.c'
$generatedMode2SplitSource = Join-Path $projectRoot 'iso\local-analysis\xboxrecomp-generated-xpp-untraced-current\gen\recomp_0018.c'
$kernelTraceSource = Join-Path $projectRoot 'local-tools\xboxrecomp\src\kernel\kernel_bridge.c'
$kernelThreadSource = Join-Path $projectRoot 'local-tools\xboxrecomp\src\kernel\kernel_thread.c'
$kernelHalSource = Join-Path $projectRoot 'local-tools\xboxrecomp\src\kernel\kernel_hal.c'
$runtimeMainSource = Join-Path $projectRoot 'local-tools\steel-battalion-game\src\main.c'
$msbuild = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe'
$stagedExe = Join-Path $traceDir 'your_game_recomp.exe'
# The generated vcxproj writes Release symbols to the project-root PDB path
# recorded in ProgramDataBaseFile, not Release\your_game_recomp.pdb. The latter
# can remain stale across builds and would silently mismatch the staged EXE.
$stagedPdb = Join-Path $buildRoot 'your_game_recomp.pdb'
$stagedMap = Join-Path $traceDir 'your_game_recomp.map'
$tracePdb = Join-Path $traceDir 'your_game_recomp_producer_trace.pdb'
$traceMap = Join-Path $traceDir 'your_game_recomp_producer_trace.map'
$archiveDir = Join-Path $buildRoot 'diagnostic-backups'

foreach ($path in @($projectFile, $kernelProject, $usbProject, $apuProject, $nv2aProject, $videoProject, $generatedSource, $generatedInputSource, $generatedMenuSource, $generatedLoaderSource, $generatedAudioSource, $generatedFileCopySource, $generatedPreloadSource, $generatedMode2SplitSource, $kernelTraceSource, $kernelThreadSource, $kernelHalSource, $runtimeMainSource, $msbuild)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Required build input is missing: $path"
    }
}

$requiredLibraries = @(
    'xboxrecomp\src\audio\Release\xbox_dsound.lib',
    'xboxrecomp\src\usb\Release\xbox_usb.lib',
    'xboxrecomp\src\input\Release\xbox_input.lib',
    'xboxrecomp\src\apu\Release\xbox_apu.lib',
    'xboxrecomp\src\nv2a\Release\xbox_nv2a.lib',
    'xboxrecomp\src\video\Release\xbox_video.lib',
    'xboxrecomp\src\d3d\Release\xbox_d3d8.lib',
    'xboxrecomp\src\video\Release\xbox_vulkan_volk.lib',
    'dsp56300-cargo\x86_64-pc-windows-msvc\release\dsp56300_emu_ffi.lib'
)
foreach ($library in $requiredLibraries) {
    $path = Join-Path $buildRoot $library
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "A prebuilt dependency needed for the isolated link is missing: $path"
    }
}

$requiredTraceMarkers = @(
    'RECOMP_SB_DCF4_PRODUCER_TRACE',
    'RECOMP_SB_DCF4_QUEUE_TRACE',
    '[DCF4-QUEUE]',
    '[DCF4-QUEUE-CAP]',
    '[DCF4-GATE]',
    '[DCF4-GATE-CAP]',
    'sb_gate_n <= 4u',
    'sb_gate_changed',
    'sb_gate_trace_emitted < 16384u',
    'limit=16384',
    'sb_gate_n <= 4u || (sb_gate_n & 63u) == 0u || sb_gate_changed',
    'sb_gate_trace_emitted < 16384u',
    '[DCF4-GATE-CAP] attempted=%u emitted=16384 dropped=%u limit=16384',
    '[DCF4-OUTER]',
    '[DCF4-OUTER-POLL]',
    '[DCF4-OUTER-CAP]',
    '[DCF4-OUTER-POLL-CAP]',
    'sb_outer_n <= 16u || (sb_outer_n & 0x0Fu) == 0u',
    'sb_outer_emit <= 32768u',
    'attempted=%u emitted=32768 skipped=%u',
    'sb_put_trace_count < 1000000u',
    'dcf4_reset_trace_count < 1000000u',
    'sb_marker_trace_count < 1000000u',
    'call_n % 512u',
    'marker_n % 64u',
    '[SB-DMA-PUBLISH-CAP]',
    '[SB-DCF4-MARKER-CAP]',
    '[DCF4-CB-CAP]',
    'n <= 100000u',
    '[SB-PFB-POLL]',
    'sb_pfb_poll_count < 2048u',
    'RECOMP_SB_RING_POLL_TRACE_FILE',
    '[SB-RING-POLL-ENABLED]',
    '[SB-RING-POLL]',
    '[SB-RING-POLL-CAP]',
    'poll_n % 16777216ull',
    'sample_stride=16777216 limit=256'
)
foreach ($marker in $requiredTraceMarkers) {
    $match = Select-String -LiteralPath $generatedSource -SimpleMatch $marker -Quiet
    if (-not $match) { throw "Generated source is missing expected trace instrumentation: $marker" }
}

foreach ($check in @(
    @{ Path = $kernelTraceSource; Marker = '[INVALID-WAIT-ENTER]' },
    @{ Path = $kernelTraceSource; Marker = '[INVALID-WAIT-RETURN]' },
    @{ Path = $generatedSource; Marker = 'recomp_trace_guest_device_entry' },
    @{ Path = $generatedSource; Marker = '0x0020EC2Bu' },
    @{ Path = $generatedSource; Marker = '0x0020EC33u' },
    @{ Path = $generatedSource; Marker = '0x0020F26Bu' },
    @{ Path = $generatedSource; Marker = '0x0020F2B5u' },
    @{ Path = $generatedPreloadSource; Marker = 'PUSH32(esp, 0x3FFF)' },
    @{ Path = $generatedInputSource; Marker = '[SB-INPUT-DISPATCH]' },
    @{ Path = $generatedInputSource; Marker = '[SB-INPUT-TABLE]' },
    @{ Path = $generatedInputSource; Marker = '[SB-EDGE-CONSUME]' },
    @{ Path = $generatedInputSource; Marker = 'pred_c == 0x1Au' },
    @{ Path = $generatedInputSource; Marker = '[SB-SNAPSHOT]' },
    @{ Path = $generatedMenuSource; Marker = '[PILOT-LIST-CB]' },
    @{ Path = $generatedMenuSource; Marker = '[PILOT-ROW-POST]' },
    @{ Path = $generatedMenuSource; Marker = '[SB-ROSTER-BRANCH]' },
    @{ Path = $generatedMenuSource; Marker = '[SB-ROSTER-STATE]' },
    @{ Path = $generatedMenuSource; Marker = '[MENU-DISPATCH]' },
    @{ Path = $generatedMenuSource; Marker = '[MENU-RESOURCE]' },
    @{ Path = $generatedMenuSource; Marker = '[TITLE-ROUTE-RESULT]' },
    @{ Path = $generatedMenuSource; Marker = '[TITLE-ROUTE-ENTRY]' },
    @{ Path = $generatedMenuSource; Marker = '[TITLE-ROUTE-EXIT]' },
    @{ Path = $generatedMenuSource; Marker = '[TITLE-OBJECT-TIMER-GATE]' },
    @{ Path = $generatedMenuSource; Marker = '[TITLE-OBJECT-INPUT]' },
    @{ Path = $generatedMenuSource; Marker = '[TITLE-OBJECT-STATE]' },
    @{ Path = $generatedMenuSource; Marker = 'RECOMP_TITLE_OBJECT_GATE_TRACE' },
    @{ Path = $generatedMenuSource; Marker = '[MENU-OBJECT-GATE]' },
    @{ Path = $generatedMenuSource; Marker = '[MENU-CALLBACK-GATE]' },
    @{ Path = $generatedMenuSource; Marker = 'RECOMP_MENU_CALLBACK_GATE_TRACE' },
    @{ Path = $generatedInputSource; Marker = 'button_cell=%08X:%04X' },
    @{ Path = $generatedInputSource; Marker = 'tick_ms=%llu tid=%u caller=%08X parent=%08X' },
    @{ Path = $generatedMenuSource; Marker = 'GetCurrentThreadId()' },
    @{ Path = $generatedInputSource; Marker = 'GetCurrentThreadId()' },
    @{ Path = $generatedMenuSource; Marker = '[LOAD-HELPER]' },
    @{ Path = $generatedMenuSource; Marker = '[LOAD-HELPER-BRANCH]' },
    @{ Path = $generatedMenuSource; Marker = '[LOAD-HELPER-RET]' },
    @{ Path = $generatedMenuSource; Marker = '[MODE2-READY-CONSUMER]' },
    @{ Path = $generatedMenuSource; Marker = 'index=%08X path0=%08X path1=%08X' },
    @{ Path = $generatedMenuSource; Marker = 'open1=%08X open2=%08X open3=%08X stage=%08X' },
    @{ Path = $generatedMenuSource; Marker = '[LOAD-PASS-IN]' },
    @{ Path = $generatedMenuSource; Marker = '[LOAD-PASS-OUT]' },
    @{ Path = $generatedMenuSource; Marker = '[LOAD-PAIR-OUTPUT]' },
    @{ Path = $generatedMenuSource; Marker = 'RECOMP_LOAD_PAIR_OUTPUT_TRACE' },
    @{ Path = $generatedPreloadSource; Marker = '[PRELOAD-TEX00-GATE]' },
    @{ Path = $generatedPreloadSource; Marker = '[PRELOAD-TEX00-CALL]' },
    @{ Path = $generatedPreloadSource; Marker = '[MODE2-READY-ASSET-ENTER]' },
    @{ Path = $generatedPreloadSource; Marker = '[MODE2-READY-ASSET-SET]' },
    @{ Path = $generatedPreloadSource; Marker = '[MODE2-READY-SPLIT]' },
    @{ Path = $generatedMode2SplitSource; Marker = 'recomp_trace_mode2_ready_split' },
    @{ Path = $generatedMode2SplitSource; Marker = '0x00013DE7u' },
    @{ Path = $generatedPreloadSource; Marker = 'RECOMP_PRELOAD_TEX00_GATE_TRACE' },
    @{ Path = $generatedPreloadSource; Marker = '[PRELOAD-WORKER-SCHEDULE]' },
    @{ Path = $generatedPreloadSource; Marker = '[LOAD-OBJECT-INIT]' },
    @{ Path = $generatedPreloadSource; Marker = 'RECOMP_PRELOAD_WORKER_SCHEDULE_TRACE' },
    @{ Path = $generatedMenuSource; Marker = '[PRELOAD-MODE-REQUEST]' },
    @{ Path = $generatedMenuSource; Marker = 'RECOMP_PRELOAD_MODE_REQUEST_TRACE' },
    @{ Path = $generatedLoaderSource; Marker = '[LOAD-SCHED-GATE]' },
    @{ Path = $generatedLoaderSource; Marker = 'RECOMP_LOAD_SCHED_GATE_TRACE' },
    @{ Path = $generatedMenuSource; Marker = '[LOAD-STACK]' },
    @{ Path = $generatedLoaderSource; Marker = '[LOAD-STATE-CB]' },
    @{ Path = $generatedLoaderSource; Marker = 'RECOMP_LOAD_STATE_CALLBACK_TRACE' },
    @{ Path = $generatedLoaderSource; Marker = '0x00101E6Bu' },
    @{ Path = $generatedLoaderSource; Marker = '0x00101E8Bu' },
    @{ Path = $generatedLoaderSource; Marker = '0x00101F70u' },
    @{ Path = $generatedLoaderSource; Marker = '0x00101F90u' },
    @{ Path = $generatedLoaderSource; Marker = '0x00101FF6u' },
    @{ Path = $generatedLoaderSource; Marker = '0x00102017u' },
    @{ Path = $generatedLoaderSource; Marker = '0x0010203Au' },
    @{ Path = $generatedLoaderSource; Marker = '0x0010205Au' },
    @{ Path = $generatedLoaderSource; Marker = '0x0010206Bu' },
    @{ Path = $generatedLoaderSource; Marker = '0x0010208Au' },
    @{ Path = $generatedLoaderSource; Marker = '[LOAD-RENDER]' },
    @{ Path = $generatedFileCopySource; Marker = '[FILE-COPY-ENTER]' },
    @{ Path = $generatedFileCopySource; Marker = '[FILE-COPY-RETURN]' },
    @{ Path = $generatedFileCopySource; Marker = '[LOAD-HELPER-CALLBACK]' },
    @{ Path = $generatedFileCopySource; Marker = '[LOAD-HELPER-STATE]' },
    @{ Path = $generatedFileCopySource; Marker = '[THREAD-START]' },
    @{ Path = $generatedPreloadSource; Marker = '[FILE-PRELOAD-ENTER]' },
    @{ Path = $generatedPreloadSource; Marker = '[PRELOAD-WORKER-ROUTE]' },
    @{ Path = $generatedPreloadSource; Marker = 'tex_index=%04X tex16_override=%08X' },
    @{ Path = $generatedPreloadSource; Marker = '[FILE-PRELOAD-RETURN]' },
    @{ Path = $generatedAudioSource; Marker = '[SB-STREAM-STATE]' },
    @{ Path = $generatedMenuSource; Marker = 'tick_ms=%llu tid=%u site=000E18D8' }
)) {
    if (-not (Select-String -LiteralPath $check.Path -SimpleMatch $check.Marker -Quiet)) {
        throw "Generated diagnostic source is missing expected instrumentation: $($check.Marker)"
    }
}

foreach ($marker in @(
    'RECOMP_FILE_LIFECYCLE_TRACE',
    '[FILE-LIFECYCLE-OPEN]',
    '[FILE-LIFECYCLE-CLOSE]',
    '[FILE-LIFECYCLE-OPEN-CAPPED]',
    'RECOMP_FILE_FAIL_PATH_TRACE',
    '[FILE-MISS-PATH]',
    'RECOMP_FILE_IO_DETAIL_TRACE',
    'RECOMP_FILE_COPY_READ_TRACE',
    '[FILE-COPY-READ-TARGET]',
    'D:\\media\\bgm\\STRM00.WAV',
    '[FILE-COPY-READ-ENTER]',
    '[FILE-COPY-READ]',
    'RECOMP_FILE_OPEN_TARGET_TRACE',
    'RECOMP_FILE_OPEN_TARGET_LOG',
    'RECOMP_FILE_OPEN_TARGET_SKIP',
    'RECOMP_FILE_OPEN_TARGET_LIMIT',
    'bridge_trace_file_open_target',
    'bridge_file_open_target_next',
    '[FILE-OPEN-TARGET-BEGIN]',
    '[FILE-OPEN-TARGET-DONE]',
    '[FILE-OPEN-TARGET-SKIP]',
    '[FILE-OPEN-TARGET-CAP]',
    '[FILE-IO]'
)) {
    if (-not (Select-String -LiteralPath $kernelTraceSource -SimpleMatch $marker -Quiet)) {
        throw "Kernel bridge is missing required lifecycle trace instrumentation: $marker"
    }
}

foreach ($marker in @(
    'RECOMP_THREAD_OBJECT_TRACE',
    'bridge_thread_object_trace_row("STATE"',
    'bridge_thread_object_trace_row("POLL"',
    '[THREAD-OBJECT-CAP]',
    's_thread_object_trace_rows'
)) {
    if (-not (Select-String -LiteralPath $kernelTraceSource -SimpleMatch $marker -Quiet)) {
        throw "Kernel bridge is missing bounded thread-object transition tracing: $marker"
    }
}

foreach ($marker in @(
    'trace_guest_ntalloc',
    'RECOMP_MEM_RESERVE_TRACE',
    '[MEM-ALLOC]',
    '[MEM-ALLOC-CAP]',
    'requested_size < 0x400000u'
)) {
    if (-not (Select-String -LiteralPath $kernelTraceSource -SimpleMatch $marker -Quiet)) {
        throw "Kernel bridge is missing bounded large-reserve tracing: $marker"
    }
}

foreach ($marker in @(
    'RECOMP_DISPATCH_GATE_TRACE',
    '[DISPATCH-GATE]',
    '[DISPATCH-GATE-CAP]',
    'owner_at_request',
    's_dispatch_gate_trace_limit'
)) {
    if (-not (Select-String -LiteralPath $kernelHalSource -SimpleMatch $marker -Quiet)) {
        throw "Kernel HAL is missing bounded dispatch-gate ownership tracing: $marker"
    }
}

foreach ($marker in @(
    'xbox_ThreadSuspendTrace',
    '[THREAD-SUSPEND]',
    '[THREAD-SUSPEND-CAP]',
    'NtSuspendThread',
    'NtResumeThread'
)) {
    if (-not (Select-String -LiteralPath $kernelThreadSource -SimpleMatch $marker -Quiet)) {
        throw "Kernel thread source is missing bounded suspend/resume trace instrumentation: $marker"
    }
}

foreach ($marker in @(
    'RECOMP_FILE_READ_TARGET_PATHS',
    'RECOMP_FILE_READ_TARGET_LIMIT',
    '[FILE-READ-TARGET-ENTER]',
    '[FILE-READ-TARGET-DONE]',
    '[FILE-READ-TARGET-CAP]',
    'dropped_count',
    's_target_read_trace_limit'
)) {
    if (-not (Select-String -LiteralPath $kernelTraceSource -SimpleMatch $marker -Quiet)) {
        throw "Kernel bridge is missing targeted read-completion instrumentation: $marker"
    }
}

foreach ($marker in @(
    '0x406D1388u',
    'module_base=0x%llX host_rva=0x%llX',
    'RECOMP_GUEST_DEVICE_ENTRY_TRACE',
    '[DEVICE-ENTRY]',
    '[DEVICE-ENTRY-CAP]'
)) {
    if (-not (Select-String -LiteralPath $runtimeMainSource -SimpleMatch $marker -Quiet)) {
        throw "Runtime exception diagnostics are missing expected address data: $marker"
    }
}

foreach ($marker in @(
    'RECOMP_XBE_SECTION_TRACE',
    '[XBE-SECTION]',
    'XBE_SECTION_REFCOUNT_OFFSET',
    'refcount=%u->%u'
)) {
    if (-not (Select-String -LiteralPath $kernelTraceSource -SimpleMatch $marker -Quiet)) {
        throw "Kernel bridge is missing bounded XBE section tracing: $marker"
    }
}

# The warm project predates the NV2A tile binner. Refresh only CMake's project
# files in place, using the cached dependencies and preserving object outputs.
$binnerSource = Join-Path $projectRoot 'local-tools\xboxrecomp\src\video\nv2a_depth_tiles.c'
if ((Test-Path -LiteralPath $binnerSource -PathType Leaf) -and
    -not (Select-String -LiteralPath $videoProject -SimpleMatch 'nv2a_depth_tiles.c' -Quiet)) {
    if (Get-Process | Where-Object ProcessName -like 'your_game_recomp*') {
        throw 'Cannot regenerate shared build projects while a game process is running.'
    }
    $cache = Join-Path $buildRoot 'CMakeCache.txt'
    $cmakeRecord = @(Select-String -LiteralPath $cache -Pattern '^CMAKE_COMMAND:INTERNAL=(.+)$')
    if ($cmakeRecord.Count -ne 1) { throw 'Could not identify the cached CMake executable.' }
    $cmake = $cmakeRecord[0].Matches[0].Groups[1].Value
    if (-not (Test-Path -LiteralPath $cmake -PathType Leaf)) { throw 'Cached CMake executable is unavailable.' }
    & $cmake -S (Split-Path -Parent $buildRoot) -B $buildRoot '-DFETCHCONTENT_FULLY_DISCONNECTED=ON'
    if ($LASTEXITCODE -ne 0 -or -not (Select-String -LiteralPath $videoProject -SimpleMatch 'nv2a_depth_tiles.c' -Quiet)) {
        throw 'Warm project regeneration failed to register the Vulkan tile binner.'
    }
}

New-Item -ItemType Directory -Path $traceDir -Force | Out-Null
$kernelOutDirArg = '/p:OutDir=' + (Join-Path $buildRoot 'xboxrecomp\src\kernel\Release') + '\\'
& $msbuild $kernelProject '/nologo' '/m' '/t:Build' '/p:Configuration=Release' '/p:Platform=x64' '/p:BuildProjectReferences=false' $kernelOutDirArg '/v:minimal'
if ($LASTEXITCODE -ne 0) { throw "Kernel trace-library build failed with exit code $LASTEXITCODE" }
$usbOutDirArg = '/p:OutDir=' + (Join-Path $buildRoot 'xboxrecomp\src\usb\Release') + '\\'
& $msbuild $usbProject '/nologo' '/m' '/t:Build' '/p:Configuration=Release' '/p:Platform=x64' '/p:BuildProjectReferences=false' $usbOutDirArg '/v:minimal'
if ($LASTEXITCODE -ne 0) { throw "USB trace-library build failed with exit code $LASTEXITCODE" }
$apuOutDirArg = '/p:OutDir=' + (Join-Path $buildRoot 'xboxrecomp\src\apu\Release') + '\\'
& $msbuild $apuProject '/nologo' '/m' '/t:Build' '/p:Configuration=Release' '/p:Platform=x64' '/p:BuildProjectReferences=false' $apuOutDirArg '/v:minimal'
if ($LASTEXITCODE -ne 0) { throw "APU trace-library build failed with exit code $LASTEXITCODE" }
$nv2aOutDirArg = '/p:OutDir=' + (Join-Path $buildRoot 'xboxrecomp\src\nv2a\Release') + '\\'
& $msbuild $nv2aProject '/nologo' '/m' '/t:Build' '/p:Configuration=Release' '/p:Platform=x64' '/p:BuildProjectReferences=false' $nv2aOutDirArg '/v:minimal'
if ($LASTEXITCODE -ne 0) { throw "NV2A trace-library build failed with exit code $LASTEXITCODE" }
# The final link disables project references. Refresh the presenter in the
# same cache so a changed Vulkan source cannot leave a stale library linked.
$videoOutDirArg = '/p:OutDir=' + (Join-Path $buildRoot 'xboxrecomp\src\video\Release') + '\\'
& $msbuild $videoProject '/nologo' '/m' '/t:Build' '/p:Configuration=Release' '/p:Platform=x64' '/p:BuildProjectReferences=false' $videoOutDirArg '/v:minimal'
if ($LASTEXITCODE -ne 0) { throw "Video trace-library build failed with exit code $LASTEXITCODE" }
$outDirArg = '/p:OutDir=' + $traceDir + '\\'
# Generated diagnostic chunks use bounded fprintf(stderr, ...) probes but do
# not all carry the stdio declaration. Force-include stdio without changing
# game semantics; trace-only getenv use is declared by its generated chunk.
& $msbuild $projectFile '/nologo' '/m' '/t:Build' '/p:Configuration=Release' '/p:Platform=x64' '/p:BuildProjectReferences=false' '/p:ForcedIncludeFiles=stdio.h' $outDirArg '/v:minimal'
if ($LASTEXITCODE -ne 0) { throw "MSBuild failed with exit code $LASTEXITCODE" }
if (-not (Test-Path -LiteralPath $stagedExe -PathType Leaf)) {
    throw "Build completed without producing the staged executable: $stagedExe"
}
if (-not (Test-Path -LiteralPath $stagedPdb -PathType Leaf)) {
    throw "Build completed without producing the matching diagnostic PDB: $stagedPdb"
}
if (-not (Test-Path -LiteralPath $stagedMap -PathType Leaf)) {
    throw "Build completed without producing the matching linker map: $stagedMap"
}
if ((Get-Item -LiteralPath $stagedExe).Length -lt 10MB) {
    throw "Staged executable is unexpectedly small; existing trace executable was preserved."
}

if ($isSideBySide) {
    Move-Item -LiteralPath $stagedExe -Destination $traceExe
    # Keep the shared Release PDB as a build input; the isolated executable
    # receives its own matching symbol copy.
    Copy-Item -LiteralPath $stagedPdb -Destination $tracePdb
    Move-Item -LiteralPath $stagedMap -Destination $traceMap
    "Built isolated producer-trace candidate without replacing any existing executable: $traceExe"
    return
}

if (Test-Path -LiteralPath $traceExe) {
    New-Item -ItemType Directory -Path $archiveDir -Force | Out-Null
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $archivedExe = Join-Path $archiveDir "your_game_recomp_producer_trace-$stamp.exe"
    Move-Item -LiteralPath $traceExe -Destination $archivedExe
}
if (Test-Path -LiteralPath $tracePdb) {
    New-Item -ItemType Directory -Path $archiveDir -Force | Out-Null
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $archivedPdb = Join-Path $archiveDir "your_game_recomp_diag-$stamp.pdb"
    Move-Item -LiteralPath $tracePdb -Destination $archivedPdb
}
if (Test-Path -LiteralPath (Join-Path $traceDir 'your_game_recomp_producer_trace.pdb')) {
    New-Item -ItemType Directory -Path $archiveDir -Force | Out-Null
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $archivedPdb = Join-Path $archiveDir "your_game_recomp_producer_trace-old-$stamp.pdb"
    Move-Item -LiteralPath (Join-Path $traceDir 'your_game_recomp_producer_trace.pdb') -Destination $archivedPdb
}

Move-Item -LiteralPath $stagedExe -Destination $traceExe -Force
Move-Item -LiteralPath $stagedPdb -Destination $tracePdb -Force
"Built separate producer-trace executable: $traceExe"

