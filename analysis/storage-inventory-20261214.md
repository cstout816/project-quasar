# Storage inventory — 2026-12-14

Source: per-folder measurements taken 2026-12-13 18:35–18:40 local time (top level, second level,
diagnostic roots, and a reference scan of docs and build files). On-disk means allocated bytes after
NTFS compression. "Referenced" means the folder name appears in current docs (`docs/`, `analysis/`,
`README.md`, `AGENTS.md`) and/or in build inputs (CMake, vcxproj, build scripts).

After the inventory, the seven retired candidates (c08, c10, c15, c21, c23, c25, c27) were deleted
under `analysis/superseded-candidate-retirement-c08-c27-20261214.json`. That freed 435.7 MB on disk
(1,189 MB logical). Nothing else was deleted or compressed.

Added since: the `lc01-launcher-contract` side-by-side candidate (exe/map/pdb, 170 MB logical), the run logs
`lc01-run-contract-b` and `lc01-run-noargs`, and a fresh contract save directory at
`%TEMP%\quasar-lc01-save-20261214` (sparse partitions plus cache, about 170 MB allocated; outside the
workspace and safe to delete once it is no longer needed).

## Totals

| Area | Logical MB | On disk MB | Notes |
|---|---:|---:|---|
| `iso\` | 71,352 | 15,070 | ISO + local-analysis (saves, logs, disassembly, game files) |
| `local-tools\` | 13,675 | 11,102 | game source/build, RE tools, Rust DSP, analysis deps |
| `C:\Project\` (outside workspace) | — | 3,718 | Ghidra project, old test trees, 172 inventory CSVs |
| `launcher\` | 216 | 216 | mostly `bin`/`obj` output |
| `.git` | 114 | 114 | |
| `analysis\` + `tools\` | 140 | 119 | |

Diagnostic roots the guard counts, after the deletion: 3,411.5 MB allocated / 6,279.7 MB logical
(limits 4,096 MiB / 16,384 MiB).

## Largest folders

| Folder | Logical MB | On disk MB | Referenced | Suggested action |
|---|---:|---:|---|---|
| `iso\Steel Battalion (USA).iso` | 7,463 | 6,399 | docs | Keep. Original input, already compressed. |
| `iso\local-analysis\game_files` | 1,725 | 1,717 | docs + compiled-in game dir | Keep. Runtime reads it; compressing slows loads. |
| `ProducerTrace-Candidates` (now ~66 builds) | 3,227* | 2,148* | docs | Retire superseded candidates individually with hash manifests. Keep c52, r513, the q-series in use and anything current docs cite. |
| `local-tools\reverse-engineering` | 1,834 | 1,601 | docs | Keep; ~970 MB is still uncompressed. Could be compressed. |
| `local-tools\rust-dsp` | 1,443 | 1,600 | docs | Mostly Cargo `target\` output. Rebuildable: candidate for `cargo clean` or compression. |
| `local-tools\analysis-deps` | 1,428 | 1,428 | docs | Third-party tool installs. Could be compressed. |
| `iso\local-analysis\logs` | 2,311 | 1,005 | docs | Evidence. Already mostly compressed. Keep. |
| `local-tools\ghidra-analysis` | 1,006 | 919 | docs | Compressed already. Keep. |
| `saves-m3-route-file-read-copy-20261023` | 5,172 | 910 | docs + default run save | Keep (default `Start-ProducerTrace` save dir). |
| Five other `saves-m3-*` copies | ~21,600 | ~818 | 4 docs, 1 none (`r644-empty-route`) | Sparse/compressed. `r644-empty-route` is unreferenced: candidate to retire after a zero-data check. |
| `build-xpp-seeded\dsp56300-cargo` | 485 | 485 | build | Keep (build input). |
| `build-xpp-seeded\Release` | 421 | 397 | build | Keep. |
| Six `xboxrecomp-disasm*` / `xid-post-config-xpp-disasm` / `xboxrecomp-dpc-seeded-v3`/`-v6` | ~1,580 | ~1,290 | none | Unreferenced generated disassembly. Rebuildable from the XBE. Candidates to compress (or retire with a manifest). |
| `xboxrecomp-dpc-seeded` | 316 | 316 | docs | Keep; could be compressed. |
| `your_game_recomp.dir` (obj) | 191 | 191 | build | Intermediate objects. Rebuildable; keep for incremental builds. |
| `Release-verification` | 132 | 132 | docs | Keep. |
| `ghidra-xbe-20261021` | 119 | 118 | none | Unreferenced. Candidate to compress or retire. |
| `C:\Project\GhidraAnalysis` | 2,782 | 2,782 | — | Outside workspace; AGENTS.md forbids new `C:\Project` trees. Ask before moving or compressing. |
| `C:\Project\*.csv` (172 old inventories) | — | 771 | none | Superseded inventory snapshots. Candidates to compress into one archive. |
| `C:\Project\sb-r493-disasm-seeded`, `sb-r511-memory-test` | — | 128 | none | Old test trees. Candidates to retire. |

\* After removing the seven retired candidates from the 4,416 / 2,584 MB measured before.

Of 269 folder names checked, 172 appear neither in docs nor build files; most are small log folders.

## Suggested next steps (not done, need approval)

1. Compress, without deleting, the rebuildable and unreferenced trees: the six disassembly folders,
   `ghidra-xbe-20261021`, `reverse-engineering`, `analysis-deps`. Estimated saving 1.5–2.5 GB.
2. Clean `rust-dsp\target` (rebuildable): ~1.5 GB.
3. Pack the 172 old `C:\Project\*.csv` inventories into one compressed archive: ~700 MB.
4. Continue candidate retirement in small hash-recorded batches as campaign candidates are superseded.
