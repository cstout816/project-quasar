# Project working rules

## Diagnostic work

- Read only the top current checkpoint in `analysis/CURRENT_STATUS.md` first. Historical reports are evidence, not instructions to run another experiment.
- Builds and game runs are not limited in number (owner decision, 2026-12-15). Use `tools/Build-ProducerTrace.ps1 -SideBySideName <id>` and `tools/Start-ProducerTrace.ps1 -RunName <id> ...`. Both call `Assert-DiagnosticDiskSpace` from `tools/DiagnosticSafety.ps1`, which refuses to start when less than 10 GiB would stay free.
- Before each build or run, state what it tests and what result would change the next step. After it, record the outcome in the current checkpoint. A plateau, crash or inconclusive result ends that attempt; do not repeat an unchanged attempt without a reason.
- Do not inflate the SSD. Delete or losslessly archive superseded candidate bundles (`local-tools/steel-battalion-game/build-xpp-seeded/ProducerTrace-Candidates/<id>`) once a newer candidate replaces them, and compress closed run directories under `iso/local-analysis/logs`. Keep the current best candidate, the r513 loading reference and the exact c52 reference.
- Never copy entire saves, partition images, extracted assets, ISOs, source checkouts or build trees for a run. Reuse existing inputs and preserve nonzero user data.
- Do not create external `C:\Project` backup trees or recurring/background diagnostic jobs.
- The goal requires two successful original Mission 00 completions on one candidate using ordinary mapped controls, a usable view and measured responsive 30 FPS at 640×480, genuine results and saved progression after restart. Keep title waits, loading, audio, translation and rendering evidence distinct.

## Source layout

`local-tools/xboxrecomp` is a checkout of upstream xboxrecomp v0.13.1 (`193e299`). Its local changes are carried in this repository as patches under `patches/`; regenerate the matching patch after changing it.

Run `tools/tests/DiagnosticSafety.Tests.ps1` after changing `tools/DiagnosticSafety.ps1`. It never builds or starts the game.
