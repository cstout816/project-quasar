"""Execute the actual generated CPU probe with the existing runtime stack macros."""

import importlib.util
import os
import subprocess
import tempfile
from pathlib import Path


path = Path(__file__).resolve().parents[1] / "Apply-BinkCpuProbe.py"
spec = importlib.util.spec_from_file_location("cpu_probe", path)
cpu_probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cpu_probe)

_, _, probe = cpu_probe.get_probe(cpu_probe.CHUNK.read_text(encoding="utf-8"))

HARNESS = r"""
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_ebp, g_seh_ebp;
RECOMP_TLS int g_df;

void recomp_unimpl(const char *mnemonic, uint32_t address)
{
    (void)mnemonic;
    (void)address;
}

PROBE

static int check(uint32_t cached, uint32_t flags, uint32_t expected, int direction)
{
    const uint32_t incoming = 0x1234;
    uint32_t result;
    g_esp = incoming;
    g_ebp = 0x9876;
    g_ebx = 0x2468ace0;
    g_df = direction;
    MEM32(0x302A70) = cached;
    MEM32(0x6ED528) = 0xABCD;
    MEM32(incoming) = 0x13245768;
    MEM32(incoming + 4) = flags;
    MEM32(incoming + 8) = 0xDEADBEEF;
    sub_001FCBC0();
    result = MEM32(0x6ED528);
    if (result != expected || g_esp != incoming + 4 || g_ebx != 0x2468ace0 ||
        MEM32(incoming) != 0x13245768 || MEM32(incoming + 4) != flags ||
        MEM32(incoming + 8) != 0xDEADBEEF || g_df != direction ||
        MEM32(0x302A70) != (cached & 0x80000000 ? 1u : cached)) {
        fprintf(stderr, "cached=%08X flags=%08X result=%u esp=%08X ebx=%08X cache=%u\n",
                cached, flags, result, g_esp, g_ebx, MEM32(0x302A70));
        return 1;
    }
    return 0;
}

int main(void)
{
    int host[4], failures = 0;
    void *ram = calloc(1, 0x700000);
    if (!ram) return 2;
    g_xbox_mem_offset = (ptrdiff_t)ram;
    /* Independent native leaf check: MMX must be available on this x86-64 host. */
    __cpuid(host, 1);
    if (!(host[3] & (1 << 23))) return 2;
    failures += check(0xFFFFFFFFu, 3, 1, 0);
    failures += check(0x80000000u, 0x40003, 0, 1);
    failures += check(1, 3, 1, 0);
    failures += check(1, 0x40003, 0, 1);
    failures += check(0, 3, 0, 0);
    free(ram);
    printf("Generated CPU probe: %d/5 checks passed\n", 5 - failures);
    return failures != 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    source = work / "probe.c"
    source.write_text(HARNESS.replace("PROBE", probe), encoding="utf-8")
    include = cpu_probe.ROOT / "local-tools/xboxrecomp/templates/runtime"
    output = work / "probe.exe"
    subprocess.run(
        [os.environ.get("CC", "cl.exe"), "/nologo", "/TC", "/std:c11",
         "/I" + str(include), str(source), "/Fe:" + str(output)],
        cwd=work, check=True,
    )
    subprocess.run([str(output)], cwd=work, check=True)
