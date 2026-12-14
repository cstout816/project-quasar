# Project Quasar launcher

The launcher is a Windows x64 .NET 10 WinForms app with a separate update bootstrap. Setup installs for the current user without elevation, by default to `%LOCALAPPDATA%\Programs\Project Quasar`. Open the Start menu entry or optional desktop shortcut to run `ProjectQuasar.exe`. Use **Installed apps → Project Quasar → Uninstall** to remove it. Player settings, profiles and launcher-managed saves live in `%LOCALAPPDATA%\Project Quasar`. Keep your own game data in a separate location. Setup upgrades and uninstall preserve player data, and uninstall removes only Setup-owned files and known managed update files. Older update caches without a file receipt can remain.

Setup and the portable ZIP use the x64 .NET 10 **Desktop Runtime** installed on the PC. Setup checks for it and offers the Microsoft download before installing. Install the Desktop Runtime separately for a portable copy. Microsoft currently lists Windows 11 and applicable Windows 10 LTSC/Enterprise versions. [Microsoft runtime download](https://dotnet.microsoft.com/en-us/download/dotnet/10.0) · [Supported Windows versions](https://learn.microsoft.com/en-us/dotnet/core/install/windows)

## Build, package and test

From the repository root on Windows, use the x64 .NET 10 SDK, PowerShell 7, and Inno Setup 7.1.1. Set `$iscc` to the full path to `ISCC.exe` on the build machine. Use a new output directory for each build. [Inno Setup compiler release](https://github.com/jrsoftware/issrc/releases/tag/is-7_1_1)

```powershell
dotnet build launcher/App/App.csproj -c Release -t:Rebuild
dotnet build launcher/Bootstrap/Bootstrap.csproj -c Release -t:Rebuild
dotnet build launcher/PatchTool/PatchTool.csproj -c Release -t:Rebuild
dotnet build launcher/SetupGuard/SetupGuard.csproj -c Release -t:Rebuild
pwsh -NoProfile -File launcher/Package-Launcher.ps1 -Version 0.2.0 -IncludeInstaller `
    -IsccPath $iscc -OutputDirectory launcher/artifacts/windows-release
pwsh -NoProfile -File launcher/Test-Installer.ps1 -IsccPath $iscc
powershell -NoProfile -ExecutionPolicy Bypass -File launcher/Test-Launcher.ps1 `
    -PortablePackage launcher/artifacts/windows-release/quasar-portable-0.2.0-win-x64.zip
```

Setup contains the bootstrap, the bundled launcher, and a small maintenance helper. The portable ZIP contains the bootstrap EXE, its DLL, dependency and runtime configuration JSON files, and `Core.dll`. Its `bundled/` directory contains the corresponding five launcher files, which are also the only files in the launcher-update ZIP. To use portable mode, extract into a user-writable directory and open `ProjectQuasar.exe`. The packaging command generates the release manifest beside the archives. Distribute only the named release assets. The `build/` directory is intermediate output. Game data, runtime packages, drivers, signing keys, and player files stay separate.

`Test-Installer.ps1` generates a temporary signing key, three versioned fixture packages, and an isolated player directory. It tests Setup and the Windows uninstall entry, launching from the installed Start menu shortcut with the stub runtime, running-process and staged-update guards, signed self-update, bootstrap servicing, downgrade protection, manual rollback, and preservation of player data on uninstall. The suite uses a simulated GitHub release feed with the production URL and asset layout. Run it in an interactive Windows session for the shortcut and launcher checks.

Pass `-PortablePackage` and `-PreviewDirectory` to `Test-Installer.ps1` to run the portable smoke test and save screenshots in the same fixture run.

The launcher uses Quasar’s original mark, graphite rounded cards and amber primary actions. The navigation rail shows an icon for each view and an amber marker on the active one. Setup steps carry green or amber status lights, the live input meters use rounded tracks with amber pedals, and Display previews the picture shape the game build will present. The navigation rail and Play card have static edge highlights when Windows transparency is enabled. Controls sit on solid backgrounds, and high contrast uses system colors. Use Tab to move through controls, Enter or Space to activate a button, and Ctrl+Tab or Ctrl+Shift+Tab to cycle through views. Enter activates the main action on Play. Controller preview polls while Controls is visible and the launcher is restored. [Windows backdrop materials](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwm_systembackdrop_type) · [.NET 10 common controls](https://learn.microsoft.com/en-us/dotnet/desktop/winforms/whats-new/net100)

Play displays an original, generated hangar illustration as a backdrop that fades in behind the title and Play button when the window is wide enough. The JPEG is embedded in the launcher and stays hidden in high contrast and narrow windows.

Run the test script with Windows PowerShell or with `pwsh -NoProfile -File launcher/Test-Launcher.ps1` and the same options. The suite uses synthetic game files, input devices and signed update fixtures. It checks first-run setup, moved files, missing builds, calibration cancellation, controller reassignment, keyboard navigation, and binding-row height at 100%, 150%, and 200%. It also verifies patched-runtime interruption, rollback, and full-package fallback. With `-PortablePackage`, it starts the extracted `ProjectQuasar.exe` and checks the stub handoff from the **Play** button. The fixture uses a temporary `--user-root`. Add `-PreviewDirectory launcher/artifacts/glass-review/previews` for screenshots of each view, first launch, missing files, disconnected controllers, and an update ready to restart at each simulated scale. It also captures Play and Controls at the minimum window size and under the high-contrast fallback.

## Setup

- The main action on **Play** guides you through setup. Choose your own legally obtained disc image or an extracted game folder containing `default.xbe`. The image reader accepts bare XDVDFS and the documented XGD1 layout with the game partition at `0x18300000`. It checks the root XBE header and retail title ID `43430002`. The launcher remembers the last valid selection and offers **Find game files** if they move. [Project disc research](milestone-1-research.md)
- Once your files are ready, **Get game update** opens Updates if a compatible build is missing. **Test controller** opens Controls and works offline before you install a build. Open **Advanced** to choose a trusted local development runtime or inspect manifest details. Diagnostic candidates and the existing `your_game_recomp*` binaries belong to the protected diagnostic workflow.
- Settings, profiles, and launcher-managed saves live under `%LOCALAPPDATA%\Project Quasar`. The launcher reads the previous `profiles\library.json` or `profiles\active.json` when initializing its new `profiles\library-v2.json`. It leaves those older files available for rollback. The launcher writes `profiles\launch.json` for the selected runtime. Use `ProjectQuasar.exe --user-root <absolute directory>` for a separate player-data directory outside the installation.
- **Play → Advanced → Copy setup summary** includes version, validation, controller, update, and recovery information. It omits paths, profile and controller names, device identifiers, and raw exception messages. **Copy technical details** includes the local manifest information and latest technical error. Review it before sharing because it can include personal paths.
- **Display** leads with Original at 640×480 and 4:3. It shows what the game build will use, explains why a saved preference falls back, and exposes supported window modes. **Advanced** keeps saved preferences and experimental settings. The runtime owns internal rendering resolution and simulation timing.

## Runtime contract v1

Place a manifest such as the following next to the local development runtime and select it in **Play → Advanced**. The names and versions below are examples.

```json
{
  "schema": 1,
  "version": "1.0.0",
  "platform": "win-x64",
  "executable": "Quasar.Runtime.exe",
  "workingDirectory": ".",
  "dataFormats": ["extracted"],
  "capabilities": ["input-profile-v1", "original-640x480"],
  "minimumLauncher": "0.1.0",
  "maximumLauncherExclusive": "1.0.0"
}
```

The executable and working directory resolve relative to the manifest and stay within its directory. Managed runtimes use the fixed filename `quasar-runtime.json`. The launcher validates the Windows AMD64 executable and starts it directly with individual Windows argument values. It clears inherited `RECOMP_*` and `QUASAR_*` variables from the child environment. Local runtime selection is explicit. The launcher does not translate the contract into diagnostic flags.

| Arguments | Consumer |
| --- | --- |
| `--quasar-contract 1` | Validate the protocol before startup. |
| `--game-data <absolute path> --game-data-format <extracted or xdvdfs>` | Load user-owned data from the selected directory or image. Advertise only the implemented formats in `dataFormats`. |
| `--save-dir <absolute path>` | Redirect writable Xbox storage to the separate launcher save directory. |
| `--input-profile <absolute JSON path>` | When declaring `input-profile-v1`, load schema 1 and consume device states in the runtime’s XID mapping. |
| `--graphics-json <JSON argument>` | When declaring `original-640x480`, consume `mode`, `width`, `height`, `aspect`, `vSync`, `frameCap` and `experimental`. The size refers to output. A zero cap delegates to the runtime’s original timing. |

Graphics capabilities are `original-640x480`, `borderless`, `fullscreen`, `output-resolution`, `widescreen`, `vsync` and `frame-cap`. The base capability requires windowed 640×480 and a preserved 4:3 viewport. Each additional capability requires the corresponding presenter functionality. The launcher clamps and filters options when preparing the process.

The game runtime supports contract v1 through `patches/steel-battalion-launcher-contract-v1.patch`, which adds `src/quasar_contract.c` and `src/quasar_contract.h` to the game source and calls the parser from `main.c` before any game-data access. With `--quasar-contract 1` the runtime takes the XBE and DVD root from `--game-data` (format `extracted` only; `xdvdfs` images are rejected), uses `--save-dir` for all writable Xbox storage and creates it if missing, and installs its ordinary play profile itself, so it needs no inherited `RECOMP_*` variable. It accepts only `original-640x480` graphics: other `--graphics-json` requests are logged and fall back to windowed 640×480 at 4:3. `--input-profile` must be an absolute path to a JSON object of at most 4 MiB; it is validated and logged but not yet used, so the runtime keeps its built-in XID mapping. Invalid, unknown or duplicated arguments stop the launch with a `[QUASAR] launcher contract rejected` message. Without `--quasar-contract` the runtime keeps its old behaviour (compiled-in `YOUR_GAME_DIR`, `RECOMP_SAVE_DIR`, environment switches). The CMake option `QUASAR_RUNTIME_PACKAGE` (off by default) stages `quasar-runtime\quasar-runtime.exe`, a hard link to the built executable, and its manifest next to the build output; `patches/quasar-runtime.example.json` shows the manifest, which advertises only `extracted` and `original-640x480`. Verified 14 December 2026 (lc01): under a clean environment with contract arguments, the runtime printed its `[QUASAR]` selection lines, formatted a fresh save directory and reached "Starting game..." with frames drawn. A no-argument launch of the same build printed no `[QUASAR]` lines and booted as before.

## Controls

Switch profiles and see connected devices at the top of **Controls**. Search actions by label, group, or binding ID. Select an action and use **Change binding** to replace the selected input, or **Add input** to keep it and make an alternate. **Calibrate** guides a selected axis through stick center and both ends of travel, or through fully released and pressed pedal positions. Live input shows the response and Cancel keeps the existing binding. **Advanced** contains profile import, export, and presets, along with manual values and raw XID reports. Conflicting sources are marked and block Play when the runtime consumes the profile.

The Windows joystick backend uses configured DirectInput instance GUIDs when Windows reports a unique identity. These bindings can follow the same instance across slot changes on that PC. XInput and joysticks without a unique identity use connection-only identifiers that expire on an observed topology change or after the launcher input source is reopened. For a missing device, **Reassign device** lists devices with the required controls and asks you to identify the exact target by moving or pressing a control. A matching model name alone never restores an assignment. [Microsoft DirectInput device instance identifiers](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416610%28v%3Dvs.85%29)

Profiles with guided pedal calibration can include optional `pedal` endpoints and a friendly `deviceName` on bindings. A compatible runtime still needs to consume these endpoints and the `dinput:` identifiers. Connection-only IDs describe launcher preview assignments and require a runtime handoff mechanism to identify the same endpoint in another process.

The mapper models momentary buttons, physical maintained positions and edge-triggered keyboard/gamepad alternatives. It writes the same 26-byte Steel Battalion report fields documented by the existing XboxRecomp patch. Disconnect releases momentary values and clears switch latches and selected positions owned by that device. For native integration, feed those reports into the Steel Battalion route at `usb_gamepad_report` in `src/usb/usb_gamepad.c`, preserving the generic Xbox path and first-port semantics. The launcher frees its preview device handles before Play so a compatible runtime can open them. [Project controller research](community-compatibility-preservation.md) · [Existing report-path fixture](../tools/tests/steel-battalion-xid-startup.c)

The original controller target is a passive Xbox-controller-to-USB adapter forwarding **0A7B:D000**, with an explicitly installed WinUSB driver and a registered device interface. The launcher never installs or replaces drivers. When it receives a valid report on interrupt IN endpoint `0x82`, it prioritizes that report in preview. Indicator lights are shown separately based on interrupt OUT endpoint `0x01`. Sending LED reports requires the runtime to route its USB output into a hardware backend. Hardware verification is pending for original input, lights and generic devices. [USB report reference](https://xboxdevwiki.net/XID#Steel_Battalion_Controller)

## GitHub update and signing

The launcher checks the latest stable GitHub Release in `cstout816/project-quasar`. Manual checks and optional startup checks offer updates for review. The Updates view shows byte progress for each signed download and reports verification, pending restart, and rollback availability. Play requires no connection. Launcher and runtime versions advance independently. A runtime-only update preserves the active launcher’s established compatibility range. The staged runtime must also accept the resulting launcher version before the bootstrap can switch the pair. [GitHub Releases API](https://docs.github.com/en/rest/releases/releases#get-the-latest-release)

- The Windows release uses `quasar-win-x64-v2.json` and its detached binary signature `quasar-win-x64-v2.sig`. Publish the matching `quasar-setup-<version>-win-x64.exe`, `quasar-portable-<version>-win-x64.zip`, and `quasar-launcher-<version>-win-x64.zip` alongside them. Schema 2 adds `minimumBootstrap` and signed `setup` and `portable` records containing the version, filename, size and SHA-256. The common fields are `platform: "win-x64"`, `contract: 1`, `minimumRuntime` and `maximumRuntimeExclusive`. The `launcher` and optional `runtime` package records include a canonical three-part `version`, `asset`, compressed `size`, uncompressed `expandedSize` and hexadecimal `sha256`. The runtime filename is `quasar-runtime-<version>-win-x64.zip`. Legacy feeds can use schema 1 and `quasar-win-x64.json` and `.sig`. Omit those legacy assets for releases that require a newer bootstrap.
- Embed the production RSA-3072 public key in SubjectPublicKeyInfo PEM using `Package-Launcher.ps1 -PublicKeyPem <path>`. To sign locally, also pass `-SigningKeyPem <secure private PEM path>`. The script checks the pair and signs the exact JSON bytes with RSA-PSS/SHA-256. Keep the private key on the signing host and outside the repository. Use a separate fixture key for local tests. Keep the production updater disabled until the trusted public key is embedded.
- For any future runtime release, make a flat runtime ZIP containing `quasar-runtime.json`, redistributable executables and required DLLs, matching .NET dependency/runtime config JSON if needed, and applicable license notices. Audit the runtime for embedded or adjacent proprietary material before distribution. Add its package record with the ZIP SHA-256 and exact compressed and expanded sizes, then regenerate the detached signature over the final manifest bytes. The launcher script builds only the launcher assets. Release signing and publication are maintainer actions.
- The updater materializes verified packages outside the current installation and moves their completed version directories into the managed store. Choose **Restart to update** to switch immediately, or close the launcher to leave the update queued for the next launch. Once the affected processes have exited, the bootstrap atomically selects a trial in `installation.json`. The trial launcher confirms a visible startup and reports its PID and version. The bootstrap commits the pair after readiness and retains the previously active pair. On an interrupted startup it restores the saved active selection. **Updates → Recovery → Restore previous version** stages the last working pair.
- The bootstrap is serviced by Setup. If Updates requires a newer bootstrap, close the runtime and finish any pending launcher restart before running the new Setup over the same installation. Setup refuses older versions, running sessions and unresolved pending updates. It preserves the managed active and rollback versions. After installing the newer bootstrap, use Updates to switch the managed launcher. Portable users can extract the new portable package to a fresh directory and continue using the same player-data directory.

### Maintainer signing and verification

The manifest signing key authorizes self-updates. Provide the trusted RSA-3072 public PEM and the matching secured private PEM to the same build so both the Setup and portable copies embed the same trust root. Keep private keys outside the source tree and build output. The optional `-SetupSigningScript` receives the Setup EXE path and can invoke the maintainer's timestamped Authenticode signing service. Authenticode uses separate publisher credentials and is checked before the script calculates the Setup hash. Supply the signing inputs through the signing host or CI secret store.

```powershell
pwsh -NoProfile -File launcher/Package-Launcher.ps1 -Version 0.2.0 -IncludeInstaller `
    -IsccPath $iscc -MinimumBootstrap 0.2.0 -OutputDirectory launcher/artifacts/signed-release `
    -PublicKeyPem $publicPem -SigningKeyPem $privatePem -SetupSigningScript $signSetup
dotnet run --project launcher/PatchTool/PatchTool.csproj -c Release -- verify-release `
    launcher/artifacts/signed-release/quasar-win-x64-v2.json `
    launcher/artifacts/signed-release/quasar-win-x64-v2.sig $publicPem
Get-AuthenticodeSignature launcher/artifacts/signed-release/quasar-setup-0.2.0-win-x64.exe
```

If runtime assets are added after packaging, sign the final manifest bytes again and rerun verification with all listed assets beside the manifest. Publish the verified files together as a stable GitHub Release, subject to release approval. Leave build output and credentials out of the release. Builds made without a trusted public key keep GitHub updates disabled. Local fixtures use a separate key and do not sign Setup with Authenticode. Production signature verification against published GitHub assets awaits a release with maintainer credentials.

## Incremental runtime updates

Launcher 0.2.0 can use a smaller patch when GitHub supplies one for the installed managed runtime version. The patch reuses unchanged files and matching aligned 16 KiB blocks inside changed files. Affected binary files are reconstructed from the installed bytes and the downloaded changes. This is a runtime update operation and requires no game compilation on the player’s PC.

The updater checks the signed patch ZIP, hashes every reused base file, and verifies every reconstructed file against the signed target. A signed target tree fingerprint ties the patch output and the full ZIP to the same files. The complete result is staged into a separate version directory and promoted on restart. The previous version remains available for rollback, so patching saves download bandwidth and still needs disk space for a full staged runtime. A missing or unsuitable patch uses the signed full package. A modified base also uses the full package after fingerprint verification fails. A patch with a bad signature, archive hash, archive path or reconstructed target is rejected.

To generate an optional patch, use two already-built, audited runtime release directories extracted from the corresponding full ZIPs. The tool takes the base directory, target directory and new patch output path. The filename includes the runtime versions from the directories’ manifests.

```powershell
dotnet run --project launcher/PatchTool/PatchTool.csproj -c Release -- `
    'releases/runtime-1.1.0' 'releases/runtime-1.2.0' `
    'quasar-runtime-1.1.0-to-1.2.0-win-x64.patch.zip'
```

Publish the patch only when it is smaller than the full ZIP. Keep the full ZIP available for fresh installations, changed bases and launchers that use schema 1. Put the patch tool’s output record in the v2 manifest’s `runtimePatches` array. Each record has `baseVersion`, `asset`, `size`, `sha256` and `targetTreeSha256`. Multiple patches must have different base versions and the same target tree fingerprint. Sign the exact final v2 JSON bytes using the RSA-PSS/SHA-256 release key.
