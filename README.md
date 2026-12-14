<div align="center">

<img src="docs/media/quasar-banner.jpg" alt="Project Quasar banner: the title and the line Return to the cockpit beside the project's original hangar illustration of an armored walker, with status tags for reaching Mission 00, the Windows launcher and the Vulkan renderer in progress." width="100%" />

**The original Steel Battalion. A native Windows future.**

A community preservation project bringing the 2002 Xbox classic to PC through static recompilation.

![Status: experimental](https://img.shields.io/badge/STATUS-EXPERIMENTAL-dca653?style=flat-square)
![Platform: Windows x64](https://img.shields.io/badge/PLATFORM-WINDOWS_x64-8fbac8?style=flat-square)
![Method: static recompilation](https://img.shields.io/badge/METHOD-STATIC_RECOMPILATION-a7ba98?style=flat-square)

[Player guide](docs/PLAYER_GUIDE.md) · [Launcher](docs/LAUNCHER.md) · [Progress](docs/PROJECT_STATUS.md) · [Controller plans](docs/community-compatibility-preservation.md) · [Contribute](#help-bring-it-back)

</div>

> [!IMPORTANT]
> **Experimental development. No playable release yet.** The Windows build reaches Mission 00, starts the VT and accepts driving and weapon inputs. Frame rate is the main blocker: scene drawing is moving from the CPU to Vulkan to reach 30 FPS. A launcher-compatible game runtime is pending. The screenshots below demonstrate the launcher with test fixtures, not a released game build.

## Return to the cockpit

Forty buttons. Twin sticks. Three pedals. A machine you have to learn to operate.

*Steel Battalion* built its identity around the physical act of piloting a Vertical Tank. Project Quasar aims to preserve that experience on Windows, with the original controller as a central compatibility target and configurable alternatives for players without one.

The original Xbox x86 code is translated ahead of time into a Windows executable using [XboxRecomp](https://github.com/sp00nznet/xboxrecomp). Compatibility code supplies the Xbox services the game expects. The goal is to keep the original campaign and its behavior intact, then establish reliable controls, rendering, sound and saves.

## Your hangar on Windows

<div align="center">
  <a href="docs/media/launcher-play.png"><img src="docs/media/launcher-play.png" alt="Project Quasar Play screen with the original hangar illustration behind the title, setup status lights and view icons" width="960" /></a>
  <br />
  <sub>Actual launcher capture from the local UI fixture. “Ready to play” and version 1.2.0 refer to a synthetic test runtime.</sub>
</div>

<table>
  <tr>
    <td width="50%"><a href="docs/media/launcher-controls.png"><img src="docs/media/launcher-controls.png" alt="Controls screen with profiles, action bindings, calibration and live axis meters" width="100%" /></a></td>
    <td width="50%"><a href="docs/media/launcher-display.png"><img src="docs/media/launcher-display.png" alt="Display screen for original presentation and runtime-supported graphics options" width="100%" /></a></td>
  </tr>
  <tr>
    <td align="center"><b>Make the cockpit yours</b><br /><sub>Profiles, searchable bindings, calibration and live input preview.</sub></td>
    <td align="center"><b>Original presentation first</b><br /><sub>640×480 and 4:3, with options filtered to runtime capabilities.</sub></td>
  </tr>
</table>

### Launcher features

| Feature | What it does |
| --- | --- |
| Guided game setup | Validates your own supported disc image or extracted folder and helps locate moved files. |
| Configurable controls | Profiles, alternate bindings, conflict detection, guided axis calibration and live response meters. |
| Device recovery | Identifies missing devices and guides reassignment using an input from the intended device. |
| Original-controller preview | Includes the Steel Battalion USB report path. Physical input, indicator lights and gameplay integration still require hardware verification. |
| Display preferences | Starts with original 640×480 / 4:3 and exposes options supported by the selected runtime. |
| Update and recovery system | Implements signed package checks, staged updates, rollback and incremental runtime patches. Production updates await a signed release. |
| Separate player data | Keeps settings, profiles and launcher-managed saves outside the installation. Setup upgrades and uninstall preserve player data. |
| Installer or portable use | Windows setup and ZIP packaging are available from source. Includes keyboard navigation and high-contrast fallback. |

**These are launcher capabilities.** Game-side profile consumption and the launch contract remain prerequisites for a supported runtime. See the [launcher guide](docs/LAUNCHER.md) for setup, source builds, testing and integration details.

## Where the game stands

**Checkpoint: November 28, 2026.** Engineering progress is reported separately from verified playability.

| Area | Verified result | Still needed |
| --- | --- | --- |
| Native execution | Local Windows AOT builds reach the original Mission 00 cockpit. | Reliable end-to-end campaign play. |
| Startup and driving | Hatch, Ignition, five startup switches, Start, gears, throttle, steering and brake responded through mapped controls. | Broader gameplay and physical-controller validation. |
| Camera and weapons | Pan, recenter and zoom responded. A target marker stayed on a contact after lock input; a main-weapon shot consumed ammunition and showed reload. | Confirmed hits, enemy defeat and completed objectives. |
| Rendering | Running cockpit instruments, terrain, mission clock and targeting display are visible. Vulkan presentation works. | Remaining artifacts and full-scene GPU rendering (in progress). |
| Performance | Two matched 640×480 running-cockpit samples measured about **2.87 FPS** on the test host. Later local builds measured about 6 FPS while driving; that run is not yet in the repository's evidence. | Responsive, measured **30 FPS** as the immediate playability target. |
| Saves | A newly created pilot reloaded after restarting. | Verified mission-win progression after restart. |
| Mission 00 | Entry, startup and driving demonstrated. | **0 of 2 required completions** on one candidate, with genuine results and saved progression. |
| Audio | Guest DSP and audio integration remain under investigation. | Verified audible output and reliable playback. |

General scene rasterization currently runs on CPU workers. GPU presentation and a narrow splash draw have been demonstrated; moving mission-scene drawing, vertex work and interrupt handling to a faster path is the active work toward 30 FPS. The reported FPS is a local diagnostic measurement, not a hardware requirement or performance promise.

[Current project progress](docs/PROJECT_STATUS.md) · [Development history](docs/archive/README.md)

## The road to a playable release

1. **Make Mission 00 usable.** Resolve rendering defects and the frame-rate bottleneck while preserving original game behavior.
2. **Prove completion and persistence.** Complete the original mission twice on one candidate and verify results and progression after restarting.
3. **Connect the launcher to a supported runtime.** Validate game-data paths, saves, controls and presentation through the documented contract.
4. **Expand compatibility.** Check the campaign mission by mission, including sound, cinematics, stability and original-controller hardware.

Higher resolutions, accessibility improvements and future *Line of Contact* research are covered in the [community preservation plan](docs/community-compatibility-preservation.md). They are planned work, not current gameplay features.

## Getting started

**Following as a player?** Start with the [player guide](docs/PLAYER_GUIDE.md). There is no playable game package to install yet. A future release will require your own legally obtained original Xbox game files.

**Exploring the launcher?** The [launcher guide](docs/LAUNCHER.md#build-package-and-test) covers source builds and packaging. It uses Windows x64 and the .NET 10 Desktop Runtime; building requires the SDK. You can explore control setup without a game runtime.

**Working on the runtime?** Read the [architecture research](docs/milestone-1-research.md), [project status](docs/PROJECT_STATUS.md) and [diagnostic workflow](docs/DIAGNOSTIC_WORKFLOW.md). Game builds and replays use a durable safety gate and bounded evidence collection. Ordinary source work does not authorize a diagnostic run.

## Help bring it back

Useful contributions include original-controller and adapter documentation, campaign knowledge, reproducible compatibility reports, renderer work and Xbox runtime research. Include the candidate or launcher version, steps taken, expected result and actual result in bug reports. Review logs and screenshots for personal paths before sharing. Never attach proprietary game files or assets.

- [Open an issue](https://github.com/cstout816/project-quasar/issues) for a focused bug report or technical proposal.
- [Steel Battalion Online](https://www.reddit.com/r/steelbattaliononline/) and the [community Discord](https://discord.gg/steelbattalion) connect the wider community.
- [Community compatibility priorities](docs/community-compatibility-preservation.md) explain the preservation goals and controller targets.

## Credits and preservation

Maintained by [Connor Stout / @cstout816](https://github.com/cstout816). Most research, code and documentation have been produced with **ChatGPT Codex**. Progress claims distinguish source changes and fixture results from behavior observed in the original game.

Built on [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp), with attribution for its MIT and xemu-derived LGPL-2.1-or-later components in [LICENSES](LICENSES/) and [third_party/licenses](third_party/licenses/). A project license has not been chosen yet; see [licensing options](docs/LICENSING.md). Release packaging requires a complete license review. The [audio DSP integration plan](docs/audio-dsp-integration-plan.md) documents that part of the compatibility work.

**Bring your own game.** This repository does not distribute the ISO, XBE, extracted game code, textures, audio or cinematics. Project Quasar is independent and is not affiliated with or endorsed by Capcom or Microsoft. Product names and trademarks belong to their respective owners.

<div align="center">
  <sub>Preserve the machine. Preserve the mission. Keep the cockpit alive.</sub>
</div>
