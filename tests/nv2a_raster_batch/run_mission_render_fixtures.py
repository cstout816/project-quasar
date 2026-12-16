"""Run focused Mission 00 renderer fixtures without building or launching the game."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def run_fixture(mode, extra=()):
    here = Path(__file__).resolve().parent
    local = here.parents[1] / "local-tools"
    recomp = local / "xboxrecomp"
    kernel = recomp / "src/kernel"
    video = recomp / "src/video"
    deps = local / "steel-battalion-game/build-xpp-seeded/_deps"
    vcvars = Path(os.environ["ProgramFiles(x86)"]) / (
        "Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat"
    )
    stubs = recomp / "tests/nv2a_raster_batch/nv2a_raster_batch_test.c"
    inputs = [kernel / "nv2a_combiner.c", kernel / "nv2a_vsh_interp.c"]
    includes = [kernel, recomp / "src", recomp / "src/nv2a", video]
    options = ["/nologo", "/std:c11", "/O2", "/fp:precise", "/wd4005"]
    links = []
    wrapper = "#define main unused_raster_fixture_main\n"
    if mode in ("dxt", "blend", "composite", "scene", "replay"):
        fixture = ("nv2a_cockpit_composite_test.c" if mode == "composite"
                   else "nv2a_vulkan_scene_test.c" if mode == "scene"
                   else "nv2a_scene_replay_test.c" if mode == "replay"
                   else f"nv2a_mission_{mode}_batch_test.c")
        inputs += [here / fixture, video / "fb_vulkan_present.c",
                   video / "nv2a_depth_tiles.c", deps / "volk-src/volk.c"]
        includes += [deps / "volk-src", deps / "vulkan_headers-src/include"]
        options += ["/DVK_USE_PLATFORM_WIN32_KHR"]
        if mode == "composite":
            options += ["/DTEST_VULKAN_COMPOSITE"]
        links += ["user32.lib", "gdi32.lib"]
        wrapper += (
            "#define xbox_vulkan_raster_textured_triangles unused_raster_stub\n"
            "#define xbox_vulkan_raster_textured_triangles_nearest_clamp unused_nearest_stub\n"
        )
    elif mode == "depth":
        inputs.append(here / "nv2a_mission_masked_depth_test.c")
    elif mode == "vertices":
        inputs.append(here / "nv2a_mission_vertex_workers_test.c")
    else:
        inputs.append(here / "nv2a_cockpit_composite_test.c")

    with tempfile.TemporaryDirectory(prefix="quasar-render-fixture-") as tmp:
        (Path(tmp) / "stubs.c").write_text(
            wrapper + f'#include "{stubs.as_posix()}"\n', encoding="utf-8"
        )
        flags = options + [f'/I"{path}"' for path in includes]
        sources = [f'"{path}"' for path in inputs] + ["stubs.c"]
        command = " ".join(flags + sources + links + ["/Fe:fixture.exe"])
        subprocess.run(f'call "{vcvars}" >nul && cl {command} && .\\fixture.exe ' + ' '.join(f'"{a}"' for a in extra),
                       cwd=tmp, shell=True, check=True, timeout=120)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("cockpit", "dxt", "blend", "composite", "depth", "vertices", "scene", "replay"))
    parser.add_argument("args", nargs="*", help="replay: capture file [out-dir], or --selftest <file>")
    opts = parser.parse_args()
    run_fixture(opts.mode, opts.args)
