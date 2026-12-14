# Licensing options

**Status:** no project license has been chosen. Without one, the code in this public repository is "all rights reserved" by default. Others can read it but have no clear right to reuse, modify or redistribute it.

This page outlines the options for a public recompilation project that ships no game files. It is a planning note, not legal advice.

## What the repository contains today

| Content | Origin | License situation |
| --- | --- | --- |
| Launcher (`launcher/`), tools (`tools/`), raster tests (`tests/`) | Project-owned | Unlicensed until a project license is chosen |
| Docs, analysis notes, README artwork (`docs/`, `analysis/`) | Project-owned | Unlicensed until a project license is chosen |
| Patches to MIT parts of XboxRecomp (most of `patches/`) | Project-owned changes to MIT code | Any project license works |
| Patches to XboxRecomp's xemu-derived APU code (14 files, such as `xboxrecomp-v0.13.1-apu-*`, `xboxrecomp-v0.13.1-dsp-*` and `preservation-xboxrecomp-current-20261029.patch`) | Changes to LGPL-2.1-or-later files | Changes to those files stay under **LGPL-2.1-or-later**, whatever the project license is |
| XboxRecomp itself | [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp), not vendored | MIT, except `src/apu/` and `src/nv2a/nv2a_regs.h`, which are xemu-derived LGPL-2.1-or-later |
| Volk, Vulkan-Headers | Fetched at build time, not vendored | MIT (Vulkan-Headers under its MIT option) |
| xemu-project/dsp56300 and its Cargo dependencies | Fetched at build time | MIT for the crate. Dependencies are mostly MIT/Apache-2.0, with some MPL-2.0 and Apache-2.0 WITH LLVM-exception. See the [dependency inventory](dsp56300-cargo-dependency-licenses.md). |
| Game ISO, XBE, generated game code, assets | Capcom / Microsoft | **Never in the repository.** Excluded by `.gitignore`; players supply their own copy. |

Notices for the third-party code are in [`third_party/licenses/`](../third_party/licenses/) and [`LICENSES/`](../LICENSES/).

The project license only covers project-owned work. It cannot relicense XboxRecomp, xemu code or the game. Because no game files are shipped, the license choice is about the recompilation and compatibility code, the launcher, and the docs.

## Options

### 1. MIT (recommended)

Short and permissive. Anyone can reuse the code, including in closed-source work, as long as the copyright notice stays.

- **For:** It matches XboxRecomp, Volk and dsp56300, so patches can go upstream to XboxRecomp without relicensing. It is the norm for recompilation projects and has the least friction for contributors.
- **Against:** Someone could ship a closed fork of the runtime or launcher.
- **Later changes:** MIT code can be folded into a GPL project later. Moving from MIT to GPL stays possible, but going the other way would need every contributor's agreement.

### 2. GPL-3.0-or-later

Strong copyleft. Anyone who distributes a modified build must publish their source under the same license.

- **For:** Forks stay open. It also leaves room to reuse GPL-licensed xemu renderer code, such as the shader generator the [Vulkan reuse audit](VULKAN_REUSE_AUDIT.md) flagged. That would still need a review of the exact notices, because some xemu code may be GPL-2.0-only, which cannot be combined with GPL-3.0.
- **Against:** Patches meant for XboxRecomp would need to be dual-licensed MIT to go upstream. Every runtime release must ship with its full source or a written offer for it. It adds friction for contributors who prefer permissive licenses.

### 3. MPL-2.0

File-level copyleft. Changes to the project's own files must stay open, but they can be combined with code under other licenses, including closed code.

- **For:** It is a middle ground that keeps the project's own files open without the reach of the GPL. It is compatible with GPL projects and already appears in the dsp56300 dependency tree.
- **Against:** It is less familiar to emulation contributors, and it still makes upstreaming to MIT XboxRecomp awkward.

### 4. Split licensing

For example, MIT for the launcher and tools, and GPL-3.0-or-later for the runtime patches.

- **For:** Each part gets the trade-off that suits it.
- **Against:** It is more to explain and enforce. Contributors have to know which license each directory uses. It only helps if the parts really are meant to be reused differently.

### Docs and artwork

Code licenses fit prose and images poorly. A common choice is **CC BY 4.0** for `docs/` and original artwork, with the code license covering everything else. Before choosing, confirm that the README banner and launcher illustrations are original to this project and contain no Capcom artwork, logos or screenshots.

## Recommendation

Use **MIT** for project-owned code. Add a short header to the 14 APU/DSP patch files noting that they modify LGPL-2.1-or-later files and remain under that license. Optionally, use CC BY 4.0 for docs and artwork.

This keeps the project in line with XboxRecomp, leaves room to upstream fixes, and keeps the option of a move to GPL open. Choose GPL-3.0-or-later instead if keeping every fork open, or reusing xemu's GPL renderer code, matters more than upstreaming to XboxRecomp.

## Things that apply whatever license is chosen

- **Bring your own game.** Never commit or attach the ISO, XBE, extracted or generated game code, textures, audio or cinematics. Keep the `.gitignore` rules for `iso/`, generated code and `local-tools/`.
- **Trademarks.** "Steel Battalion" and "Xbox" belong to their owners. Use the names only to describe compatibility, keep the existing non-affiliation statement, and avoid Capcom logos or box art.
- **AI-assisted code.** Most code and docs were produced with ChatGPT Codex. Copyright protection for purely AI-generated material is uncertain in some jurisdictions. That does not stop a license from being applied, and human selection, editing and direction can still be protected. Ask a lawyer if this matters for a release.
- **Binary releases.** A runtime release links the LGPL APU code. Ship the LGPL-2.1 text and XboxRecomp's NOTICE with it, plus the corresponding source for the LGPL parts and a way to relink or replace them. Release packaging also needs the notices for every shipped dependency, as the [launcher guide](LAUNCHER.md) notes.
- **Contributions.** State in a CONTRIBUTING file that contributions are accepted under the project license ("inbound = outbound").

## Next steps once a license is chosen

1. Add `LICENSE` at the repository root, with the copyright holder and year.
2. Add the LGPL header to the 14 APU/DSP patch files.
3. If docs use CC BY 4.0, add `docs/LICENSE` or a note in the README.
4. Update the README "Credits and preservation" section and add a license badge.
5. Add a short CONTRIBUTING note on inbound licensing.
