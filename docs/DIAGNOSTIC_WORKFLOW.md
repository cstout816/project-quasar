# Diagnostic builds and runs

Builds and game runs are not rationed (owner decision, 2026-12-15). The earlier campaign guard, with its experiment claims, approvals and build/run allowances, has been removed. `tools/DiagnosticSafety.ps1` now only checks disk space: `Assert-DiagnosticDiskSpace` refuses to start a build or run that would leave less than 10 GiB free after its reservation (512 MiB for a build, the run's `-RunStorageBudgetMiB` for a run).

## Working rules

- Before each build or run, state what it tests and which result would change the next step. Afterwards, record the outcome in the top checkpoint of `analysis/CURRENT_STATUS.md`. A plateau, crash or inconclusive result ends that attempt. Don't repeat an unchanged attempt without a reason.
- Build side by side with `tools/Build-ProducerTrace.ps1 -SideBySideName <id>`. Candidates go under `local-tools/steel-battalion-game/build-xpp-seeded/ProducerTrace-Candidates/<id>` with matching EXE, PDB and MAP files.
- Run with `tools/Start-ProducerTrace.ps1 -RunName <id> -ExecutablePath <exe> -ExpectedExecutableSha256 <sha>`. Keep the 900-second watchdog and a 64 MiB evidence budget.
- Don't fill the disk. Delete or losslessly archive a candidate once a newer one supersedes it, and compress closed run directories under `iso/local-analysis/logs`. Keep the current best candidate, the r513 loading reference and the exact c52 reference.
- Reuse existing saves and EXE/PDB/MAP bundles. Don't copy raw partition images, entire save roots, source checkouts, extracted assets or build trees. Preserve nonzero pilot saves; in Steel Battalion a destroyed mech can cost the pilot record.
- The xboxrecomp source is upstream v0.13.1 (`193e299`) plus `patches/xboxrecomp-quasar.patch`. Regenerate that patch after changing `local-tools/xboxrecomp`.

## Measuring Mission 00 frame rate

The current best candidate and its cadence are recorded in `analysis/CURRENT_STATUS.md`. Start the candidate with the Vulkan scene path, then drive it with the startup observer. The observer runs the pilot menu, startup, first gear and the forward route, and it reports scanout cadence and p99 frame time:

```powershell
.\tools\Start-ProducerTrace.ps1 -RunName <id> -ExecutablePath <exe> -ExpectedExecutableSha256 <sha> `
    -ExpectedRuntimeProfile iso/local-analysis/logs/g007-vulkan-scene-depth-run/environment.txt `
    -SaveDirectory iso/local-analysis/saves-m3-route-file-read-copy-20261023 `
    -WatchdogSeconds 900 -RunStorageBudgetMiB 64 -FramebufferDumpInterval 10 -FramebufferHistoryCount 4 `
    -Nv2aProgressPlateauSeconds 60 -RasterThreads 8 -EnableGuestCpuSnapshots -EnableThreadSuspendTrace `
    -EnableMemoryReserveTrace -EnableExtendedVma -EnableNv2aSignatureTrace -UseDmaOrderWalk `
    -EnableKeyboardInput -LoadingFocus -DisableFileReadTrace -DisableRasterPerfTrace `
    -EnableNv2aNotifyWake -EnableVulkanTexturedBatch -EnableNv2aStageProfile -EnableVulkanScene -DirectTraceOutput
python tools/Watch-Mission00EngineStartup.py <pid> iso/local-analysis/logs/<id> <exe> 0x<image-base> `
    --expected-image-sha256 <sha> --expected-map-sha256 <map-sha> --followup-sample-seconds 15 `
    --departure --measure-motion --nav-ms 150 --forward-segments 1
```

Since g037 the game runs fast enough to meet enemy fire: the mech is destroyed on the third forward segment, and from g052 even during a 30-second stationary cockpit sample. Measure with `--followup-sample-seconds 15 --forward-segments 1`. The `[VK-SCENE]` line in the run's `stderr.log` counts submits, readbacks, texture syncs and render-to-texture reads every 120 flips. `python tools/Sample-ThreadHotspots.py <pid> <map> --threads 4` samples where each thread spends its time.

Renderer changes are checked without the game by the fixtures in `tests/nv2a_raster_batch` (`python run_mission_render_fixtures.py scene`, `vertices`, `depth`, `replay <capture>`). The 4-wide vertex interpreter is checked by `tests/nv2a_vsh/build.bat`.

## Mission 00 replay

The technical checkpoint records the validated candidate hashes and run evidence. Use the retained c52 EXE with its matching PDB and MAP, the local game files and the existing pilot save root. Pick a new run name for `$experiment`.

```powershell
$candidate = 'local-tools/steel-battalion-game/build-xpp-seeded/ProducerTrace-Candidates/c52-steel-battalion-xid-startup/Release/your_game_recomp_producer_trace.exe'
$sha256 = '93220A4A0798CED56B22102E93A8F4A26014AA5A1ECAF3923F8ACBD8C4F0B72B'
$env:RECOMP_PB_WALK = 'dma'
.\tools\Start-ProducerTrace.ps1 -RunName $experiment `
    -ExecutablePath $candidate -ExpectedExecutableSha256 $sha256 `
    -SaveDirectory 'iso/local-analysis/saves-m3-route-file-read-copy-20261023' `
    -DirectTraceOutput -LoadingFocus -DisableRasterPerfTrace -DisableFileReadTrace `
    -EnableThreadSuspendTrace -EnableExtendedVma -EnableMemoryReserveTrace `
    -EnableMode2ReadinessTrace -EnableLoadStateCallbackTrace -EnableNv2aSignatureTrace `
    -EnableGuestCpuSnapshots `
    -FileReadTargetPaths @('D:\media\BIN\TEX00.BIN','Z:\TEX00.BIN') -FileReadTargetLimit 64 `
    -FramebufferDumpInterval 60 -FramebufferHistoryCount 4 -WatchdogSeconds 900 `
    -RunStorageBudgetMiB 64 -PlateauSeconds 300 -UiPlateauSeconds 240
```

Use Main Weapon at the title prompt. If the player record warning appears, acknowledge it and wait for the title prompt to return. Choose Campaign, List as New, a nonempty pilot name, the date confirmation and Normal. Allow the original intro and terrain loading to finish. In Mission 00, wait for the white fade to clear. The Xbox-style gamepad binds Y to Cockpit Hatch and left shoulder to Ignition. In the harness, the corresponding `pad-live.txt` actions are `y:5000` and `black:5000`. With keyboard input enabled, S and E operate Hatch and Ignition and number keys 6, 7, 8, 9 and 0 latch the five switches individually.

Capture the visible scene before input, the visible Hatch response and another advancing frame at least 60 seconds after the response. Match those images to the live process identity, game mode and original terrain completion. Keep the frames and evidence local with the run. For a keyboard-specific test, add `-EnableKeyboardInput` to the run.

## Mission 00 completion checklist

| Checkpoint | Acceptance evidence |
| --- | --- |
| Pilot and launch | Select the retained pilot when available. Otherwise use Campaign, List as New and the original Normal route. Record the briefing or objective display, the intro and the unfaded cockpit. c52 verified entry twice. |
| Cockpit startup | Close Hatch, press Ignition, and enable the five systems individually. Record the guest response at each step. On c58, the switches cleared the checklist and the original gauges appeared after the lamp self-test without pressing Start. Keep the transmission in neutral and release the pedals. Wait for all five startup gauges to cross the stability mark before pressing Start. Require the normal driving display and mission clock. |
| Driving and contact | Verify first gear, accelerator, steering and brake against movement and the instruments. Verify aim, lock-on and fire against their visible effects. Check any additional controls requested by the mission. |
| Objectives | Read the objective display and communications on the original route. Enumerate the required tasks from that evidence, then record each completed task and the next prompt. The expected route is to defend the base and defeat the enemy VTs. Confirm the exact targets and success rule in the original game before treating them as verified. |
| Results and save | Capture the genuine success and results screens twice on the same hashed candidate. Verify the campaign advances and the same pilot shows saved progression after restarting. |
| Playability | Measure 640×480 advancement and frame times during ordinary gameplay at the 30 FPS target. Record readable instruments, terrain, mission objects and input response. |

Start with the original startup and basic controls in sections 4 and 5 of the [Capcom manual](https://www.gamesdatabase.org/Media/SYSTEM/Microsoft_Xbox/Manual/formated/Steel_Battalion_-_Capcom_Co.%2C_Ltd..pdf).

The community account lists two enemy Vitzh but gives conflicting kill counts. Use it to find the engagement, then use the original game to verify its success condition. [Mission 00 community notes](https://steelbattalion.fandom.com/wiki/MISSION_00_Destroy_the_Guru_Division)

Check the hangar exit before the long straight drive. Original play accounts place the first enemy Vitzh near the hangar. For the next engagement check, keep the VT near the exit, look for the original flashing targeter, and retain the first visible lock, hit, and defeat as separate observations. [Original targeting instructions](https://www.gamesdatabase.org/Media/SYSTEM/Microsoft_Xbox/Manual/formated/Steel_Battalion_-_Capcom_Co.%2C_Ltd..pdf) · [Mission 00 route notes](https://steelbattalion.fandom.com/wiki/MISSION_00_Destroy_the_Guru_Division)

With the game stopped, run `python tools/Measure-Mission00SaveEvidence.py <save-root> --pilot-slot 7` for the retained DATA-007 route. Record the hashes before a completion attempt, after the game closes following the genuine results, and after reopening the same pilot. The helper hashes the pilot and mission log payloads and their 20-byte trailers separately. A changed trailer or a changed payload can identify a write. Verify that the original game displays the saved progression after relaunch.

For a display-target diagnosis, use a run with `RECOMP_FRAME_TRACE` pointing to a fresh marker file inside the run's log directory. Set `RECOMP_FRAME_TRACE_PITCH=2560` for the 32-bit 640×480 target and create the marker only after reaching the relevant screen. This captures one frame with up to 128 matching draws, three fetched positions per programmable draw, and a count of omitted matching draws. The frame-end record establishes whether the capture finished. Full-frame tracing without the pitch filter can spend several minutes logging offscreen passes during Mission 00.

For an ordered-method sample, start a run with `-EnableNv2aMethodFrame -DirectTraceOutput` and use the startup observer with `--departure --trace-method-frame`. It creates the run-local marker after the third verified throttle hold starts and requires the frame-end record before braking. Analyze the trace with `python tools/Analyze-Nv2aMethodFrame.py <run>/stderr.log`. This diagnostic mode is separate from moving cadence measurement. The compiled tracer omits bulk vertex and constant words, notifications, pattern-fence writes, and DMA publication boundaries. The group counts describe observed methods and matching snapshots. Proving safe batching also requires the omitted synchronization boundaries.

## Verification

Root `AGENTS.md` gives later agent sessions the same project rules. `tools/tests/DiagnosticSafety.Tests.ps1` checks the disk-space refusal with temporary directories. It starts neither the game nor a compiler.
