# Project Quasar status

This is the single current status document for Project Quasar. The README summarizes it; everything older lives in [docs/archive](archive/README.md).

**Last game evidence:** November 28, 2026 (Windows AOT build, Mission 00, 640×480, Ryzen 7 5700X3D test host).
**Document reconciled:** December 14, 2026.

## At a glance

| Area | Verified result | Still needed |
| --- | --- | --- |
| Native execution | Local Windows AOT builds reach the original Mission 00 cockpit. | Reliable end-to-end campaign play. |
| Startup and driving | Hatch, Ignition, five startup switches, Start, gears, throttle, steering and brake respond through mapped controls. Second gear reached 38 km/h. | Broader gameplay and physical-controller validation. |
| Camera and weapons | Pan, recenter and zoom respond. The targeter stays on a contact after lock input. A main-weapon shot reduced ammunition from 20 to 19 and showed reload. | Confirmed hits, enemy defeat and completed objectives. |
| Rendering | Cockpit instruments, terrain, mission clock and targeting display are visible. | Remaining artifacts and GPU rendering of the mission scene. |
| Performance | About **2.87 FPS** at 640×480 in two matched 15-second running-cockpit samples (median frame interval 342–343 ms). | **30 FPS** at 640×480 as the immediate target, 60 FPS later. |
| Saves | A newly created pilot reloads after restarting. | Mission-win progression verified after restart. |
| Mission 00 | Entry, startup and driving demonstrated. | **0 of 2** required completions on one candidate. |
| Audio | Guest DSP and audio integration are under investigation. | Verified audible output and reliable playback. |
| Launcher | .NET 10 launcher with setup, controls, display, updates and packaging is built and fixture-tested. | Runtime support for the launcher contract (`--quasar-contract 1`). |

## Scoreboard

Each bar counts completed checkpoints within the scope named in that row.

| Area | Progress | Scope |
| --- | --- | --- |
| Project | `██░░░░░░ 2/8` | Completed project milestones |
| AOT | `██ 2/2` | Verified XBE and built native executable |
| Boot and loading | `████ 4/4` | Title, new pilot, difficulty and first mission frame |
| Cockpit entry validation | `██ 2/2` | Same candidate with visible Hatch response and 60 seconds of progression on each launch |
| Mission 00 playthroughs | `░░ 0/2` | Original objectives completed on the same candidate, with results and saved progression verified |
| Rendering | `██░░ 2/4` | Visible intro and cockpit, then clean graphics and validated display enhancements |
| Controls | `█████░░ 5/7` | Menu, Hatch, Ignition, five switches, engine Start, mission controls and original hardware |
| Audio | `░ 0/1` | Verified mission audio |
| Performance | `░░ 0/2` | 30 FPS at 640×480 in Mission 00, then 60 FPS |
| Launch and distribution | `░░░ 0/3` | Launcher-compatible runtime, clean installation and verified package |

## Where the frame time goes

General scene rasterization runs on CPU worker threads. GPU presentation through Vulkan works, and one splash-logo draw has been ported to Vulkan. That does not yet accelerate the mission scene. See the [Vulkan migration map](VULKAN_MIGRATION_MAP.md).

The latest profiles of the running cockpit at 640×480 show:

- **Programmable draws take about 58–59%** of elapsed time. CPU primitive processing and waits account for about 42%.
- **Graphics notifications took about 18%** (131 notifications, 890 ms) in one synchronized sample. That time includes waiting for the game's interrupt acknowledgement. Where that wait spends its time is the next performance question.
- **Clears take under 1%.** About 24% of the notification sample is still unattributed.

Changes that measurably helped:

| Change | Result |
| --- | --- |
| Raster workers 4 → 8 | 2.40 → 2.87 FPS, median frame 403 → 340 ms |
| Compressed-texture block cache | Synthetic 100,000-block decode 28.44 → 2.31 ms; 393,216 reference texels matched across DXT1/3/5 |
| Texture-trace setup moved to startup | Synthetic 200-quad test 484 → 193 ms |
| Raster diagnostic settings read once | Removed repeated lookups from the hot path; executor fixture matched all 56,993 pixels |
| Vertex program decoded on program change | Vertex fixture 6.3% faster; overall cockpit frame time unchanged |
| Only used vertex operands and attributes fetched | 2,048 exact interpreter comparisons and 65,536-pixel render tests matched |

A direct color-write fast path cut a synthetic fixture from 362 to 278 ms but gained under 1% in the game, so it was removed.

The FPS figures are local diagnostic measurements, not a hardware requirement or a performance promise.

## Correctness fixes since the cockpit first appeared

These are the fixes that took the build from a white or frozen frame to a usable Mission 00 cockpit (November 24–28). Each landed with a focused test.

- **Contiguous-memory vertex arrays.** The renderer rejected valid vertex addresses in the Xbox contiguous memory window. Fixing it restored the cockpit, mission timer and terrain in the real game window.
- **Mission state dispatch.** Three original mission state handlers were missing from the AOT dispatch. The translations matched original x86 behavior in 12 isolated cases.
- **32-bit indexed draws.** A missing NV2A method for indices above 65,535 is now implemented.
- **Programmable line primitives.** Line lists, strips and loops now render, which restored the aiming display and targeting boxes.
- **Pilot save body.** A file-layer defect wrote a signature over a zeroed pilot body. The body is now preserved, and a new pilot reloads.
- **Pushbuffer bounds.** The scanner no longer follows addresses past mapped physical RAM.
- **PGRAPH FIFO gate.** Notification handling now waits for the guest to reopen FIFO access before resuming (256 test cycles).
- **Wait-logger side effect.** Tracing consumed an event signal before the game could wait on it. The logger now reads guest event state instead.

The matching XboxRecomp changes are kept as files in [`patches/`](../patches/).

## Open blockers, in order

1. **Frame rate.** 2.87 FPS against a 30 FPS target. Investigate the notification/interrupt-acknowledgement wait and primitive processing, then move mission-scene draws to Vulkan per the migration map.
2. **Mission 00 completion.** Complete the original objectives twice on one candidate and verify results and saved progression after restart.
3. **Rendering artifacts.** Remaining visual defects in the cockpit scene.
4. **Audio.** No verified audible game audio yet. See the [audio DSP integration plan](audio-dsp-integration-plan.md).
5. **Launcher contract.** The runtime still uses a compiled-in game directory. It needs to parse `--quasar-contract 1`, use the chosen game image and save directory, and only advertise graphics options the presenter honors. See the [launcher guide](LAUNCHER.md#runtime-contract-v1).
6. **Original controller hardware.** The USB report path exists. Physical input, indicator lights and gameplay integration need testing with a real controller.
7. **Licensing.** The repository has no project license yet. See [licensing options](LICENSING.md).

## History

| Period | Phase | Where it is recorded |
| --- | --- | --- |
| Oct 17–20 | Milestone 1: XBE analysis, AOT translation with XboxRecomp v0.13.1, first native boots | [Architecture research](milestone-1-research.md), [XBE tooling](xbe-tooling-and-ordinals.md) |
| Oct 20–31 | Milestone 3: title screen, input, DirectSound list corruption, DCF4 fence waits, loading plateaus (diagnostic runs up to r522) | [Development log](archive/development-log-2026-10.md), [status history](archive/project-status-history-2026-10.md) |
| Oct 31–Nov 2 | Loader and mode-2 readiness plateau after difficulty selection (runs r519–r792) | [Analysis checkpoints](archive/analysis-checkpoints-2026-10-31-to-11-02.md), [`analysis/`](../analysis/) reports |
| Nov 24 | Renamed to Project Quasar. Same build reaches the Mission 00 cockpit on two launches (about 1 FPS) | Git history |
| Nov 24–28 | Startup controls, driving, weapons, save reload, correctness fixes and profiling (2.07 → 2.87 FPS) | This document, git history |
| Nov 27–28 | Launcher added, README overhaul | [Launcher guide](LAUNCHER.md) |

**Known gap.** The repository has no record of how the build got past the November 2 mode-2 loading plateau. There are no commits between November 2 and November 24, and the November 24 status already reports the Mission 00 cockpit. If notes from that period exist on the build machine, they belong in this history.

### Superseded conclusions

Older documents still contain statements that are no longer true. Read them as history:

- "First visually verified mission frame: 0/1" and "Milestone 3 remains active" (October 30 – November 2). The mission frame is verified, and the boot and loading checkpoints are complete.
- "Stable 60 FPS" as the only performance target. The immediate target is now 30 FPS at 640×480.
- Storage totals and cleanup manifests (40–55 GiB). These describe the build machine on specific dates and are not tracked further here.

## Keeping this current

- Update the **At a glance**, **Scoreboard** and **Open blockers** sections when a result is verified in the real game. Fixture or test results go under the fix they support, not the scoreboard.
- Put long run-by-run evidence in a dated report under [`analysis/`](../analysis/) and link it from here. Do not grow this file into a log.
- Keep the README's "Where the game stands" table in step with **At a glance**.
