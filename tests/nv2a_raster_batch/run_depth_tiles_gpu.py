"""Build and run the standalone Windows Vulkan depth fixture in a temporary directory."""

import os
from pathlib import Path
import struct
import subprocess
import tempfile


def main():
    here = Path(__file__).resolve().parent
    local = here.parents[1] / "local-tools"
    video = local / "xboxrecomp/src/video"
    kernel = local / "xboxrecomp/src/kernel"
    raster_fixture = local / "xboxrecomp/tests/nv2a_raster_batch/nv2a_raster_batch_test.c"
    deps = local / "steel-battalion-game/build-xpp-seeded/_deps"
    dxc = local / "dxc-v1.9.2609/package/bin/x64/dxc.exe"
    vcvars = Path(os.environ["ProgramFiles(x86)"]) / (
        "Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat"
    )
    textured = os.environ.get("QUASAR_DEPTH_TEST_COLOR") == "1"
    defines = ["-D", "NV2A_TEXTURED_COLOR=1"] if textured else []
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        shader = path / "shader.spv"
        subprocess.run(
            [dxc, "-spirv", "-fspv-target-env=vulkan1.1", "-O3", *defines, "-E", "main",
             "-T", "cs_6_0", "-Fo", shader, video / "nv2a_depth_tiles.hlsl"],
            check=True,
        )
        (path / "depth_tiles_words.inc").write_text(
            "\n".join(f"0x{word:08x}," for (word,) in struct.iter_unpack("<I", shader.read_bytes())),
            encoding="ascii",
        )
        (path / "executor_stubs.c").write_text(
            f'#define main unused_raster_fixture_main\n#include "{raster_fixture.as_posix()}"\n',
            encoding="utf-8",
        )
        includes = [video, kernel, kernel.parent, kernel.parent / "nv2a",
                    deps / "volk-src", deps / "vulkan_headers-src/include"]
        sources = [here / "nv2a_depth_tiles_gpu.c", here / "depth_tiles_cpu_reference.c",
                   Path("executor_stubs.c"), kernel / "nv2a_vsh_interp.c",
                   kernel / "nv2a_combiner.c", video / "nv2a_depth_tiles.c", deps / "volk-src/volk.c"]
        args = [f'/I"{item}"' for item in includes] + [f'"{item}"' for item in sources]
        cpu_define = "/DNV2A_TEXTURED_COLOR=1 " if textured else ""
        command = (f'call "{vcvars}" >nul && cl /nologo /std:c11 /O2 /fp:precise /wd4005 /I. {cpu_define}'
                   + " ".join(args) + " /Fe:depth.exe && depth.exe 1 && depth.exe 4")
        environment = dict(os.environ, RECOMP_RASTER_THREADS="8")
        environment.pop("RECOMP_RASTER_PERF_TRACE", None)
        environment.pop("RECOMP_RASTER_SYNC_TRACE", None)
        subprocess.run(command, cwd=path, env=environment, shell=True, check=True, timeout=45)


if __name__ == "__main__":
    main()
