"""Compare the installed AOT callbacks with the four original x86 functions."""

import os
import runpy
import subprocess
import tempfile
from pathlib import Path


seed = runpy.run_path(str(Path(__file__).resolve().parents[1] / "Apply-BinkCallbackSeeds.py"))
from capstone.x86 import X86_OP_MEM


bodies, originals = seed["translate_callbacks"](seed["LOCAL"] / "game_files/default.xbe")
generation = seed["GEN"]
chunk = (generation / "recomp_0017.c").read_text(encoding="utf-8")
dispatch = (generation / "recomp_dispatch.c").read_text(encoding="utf-8")
if seed["update_sources"](chunk, dispatch, bodies) != (chunk, dispatch):
    raise SystemExit("The four callbacks are missing from the live AOT dispatch")
for body in bodies.values():
    if body.rstrip() not in chunk:
        raise SystemExit("The live AOT callback differs from the verified lift")

HARNESS = r"""
#include <windows.h>
#include <stdio.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esi, g_edi, g_esp, g_ebp, g_seh_ebp;
RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3, g_mm4, g_mm5, g_mm6, g_mm7;
RECOMP_TLS int g_df;

LIFTED

#undef esp
#undef eax
#undef ebx
#undef ecx
#undef edx
#undef esi
#undef edi

NATIVE

struct TestCase {
    const unsigned char *original;
    const unsigned short *relocations;
    size_t size;
    size_t relocation_count;
    uint32_t address;
    void (*lifted)(void);
    int callee_cleanup;
};
static const struct TestCase cases[] = {
    CASES
};

static unsigned char initial[0x10000], expected[0x10000], expected_buffers[0x1000];
static uint32_t native_eax, native_ebx, native_esi, native_edi, native_sp, start_sp;
static const uint32_t cursor_addresses[] = {
    0xA18DC0, 0xA18DC4, 0xA18DC8, 0xA18DCC, 0xA18DD0, 0xA18DD4
};

static int report_fault(EXCEPTION_POINTERS *e, uint32_t address, unsigned int vector, const char *side)
{
    fprintf(stderr, "%08X vector %u %s fault at %p accessing %p\n", address, vector, side,
            e->ExceptionRecord->ExceptionAddress,
            (void *)e->ExceptionRecord->ExceptionInformation[1]);
    return EXCEPTION_EXECUTE_HANDLER;
}

static void call_original(void *code, uint32_t arg1, uint32_t arg2)
{
    __asm {
        push ebx
        push esi
        push edi
        mov start_sp, esp
        push arg2
        push arg1
        mov ebx, 12345678h
        mov esi, 23456789h
        mov edi, 3456789Ah
        call code
        mov native_eax, eax
        mov native_ebx, ebx
        mov native_esi, esi
        mov native_edi, edi
        mov native_sp, esp
        mov esp, start_sp
        pop edi
        pop esi
        pop ebx
        emms
    }
}

int main(void)
{
    unsigned char *memory = VirtualAlloc(NULL, 0x820000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    unsigned char *code = VirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    const uint32_t ram = 0x310000;
    const uint32_t guest_sp = 0x320800;
    unsigned char *state, *buffer;
    unsigned int index, vector, i, failures = 0;
    if (!memory || !code) return 2;
    g_xbox_mem_offset = (ptrdiff_t)((uintptr_t)memory - 0x300000u);
    state = memory + (0xA10000 - 0x300000);
    buffer = memory + (ram - 0x300000);
    MEM32(0x302A88) = MEM32(0x302A8C) = 0x00100010;
    MEM32(0x302A90) = MEM32(0x302A94) = 0x4A854A85;
    MEM32(0x302A98) = MEM32(0x302A9C) = 0x7F007F00;
    for (i = 0; i < 256; ++i) {
        MEM32(0xA10100 + 4*i) = 0xA11000;
        MEM32(0xA11000 + 4*i) = (i * 11u) & 255u;
        MEM32(0xA18E10 + 4*i) = (i * 17u + 73) & 127u;
        MEM32(0xA19210 + 4*i) = (i * 23u + 13) & 127u;
        MEM32(0xA19610 + 4*i) = (i * 17u + 37) & 127u;
        MEM32(0xA19A10 + 4*i) = (i * 29u + 23) & 127u;
        MEM32(0xA19E10 + 4*i) = (i * 3u) & 127u;
        MEM32(0xA1A210 + 4*i) = (i * 5u) & 127u;
        MEM32(0xA1A610 + 4*i) = (i * 7u) & 127u;
        MEM32(0xA1AA10 + 4*i) = (i * 11u) & 127u;
    }
    MEM32(0xA18DC0) = ram + 0x500;
    MEM32(0xA18DC4) = ram + 0x700;
    MEM32(0xA18DC8) = ram + 0x100;
    MEM32(0xA18DCC) = ram + 0x200;
    MEM32(0xA18DD0) = ram + 0x300;
    MEM32(0xA18DD4) = ram + 0x400;
    memcpy(initial, state, sizeof(initial));
    for (index = 0; index < 4; ++index) {
        const struct TestCase *test = &cases[index];
        memcpy(code, test->original, test->size);
        for (i = 0; i < test->relocation_count; ++i) {
            uint32_t *disp = (uint32_t *)(code + test->relocations[i]);
            *disp += (uint32_t)g_xbox_mem_offset;
        }
        FlushInstructionCache(GetCurrentProcess(), code, test->size);
        for (vector = 1; vector <= 4; ++vector) {
            uint32_t arg2 = test->callee_cleanup ? 0 : vector * 2;
            for (i = 0; i < 0x1000; ++i)
                buffer[i] = (unsigned char)(i * 29u + (i >> 8) * 13u + vector);
            memcpy(state, initial, sizeof(initial));
            for (i = 0; i < _countof(cursor_addresses); ++i)
                MEM32(cursor_addresses[i]) += (uint32_t)g_xbox_mem_offset;
            for (i = 0; i < 256; ++i)
                MEM32(0xA10100 + 4*i) += (uint32_t)g_xbox_mem_offset;
            __try { call_original(code, vector, arg2); }
            __except (report_fault(GetExceptionInformation(), test->address, vector, "native")) {
                return 2;
            }
            for (i = 0; i < _countof(cursor_addresses); ++i)
                MEM32(cursor_addresses[i]) -= (uint32_t)g_xbox_mem_offset;
            for (i = 0; i < 256; ++i)
                MEM32(0xA10100 + 4*i) -= (uint32_t)g_xbox_mem_offset;
            memcpy(expected, state, sizeof(expected));
            memcpy(expected_buffers, buffer, sizeof(expected_buffers));
            memcpy(state, initial, sizeof(initial));
            for (i = 0; i < 0x1000; ++i)
                buffer[i] = (unsigned char)(i * 29u + (i >> 8) * 13u + vector);
            g_esp = guest_sp;
            g_ebx = 0x12345678;
            g_esi = 0x23456789;
            g_edi = 0x3456789A;
            MEM32(guest_sp) = 0xABCDEF12;
            MEM32(guest_sp + 4) = vector;
            MEM32(guest_sp + 8) = arg2;
            __try { test->lifted(); }
            __except (report_fault(GetExceptionInformation(), test->address, vector, "AOT")) {
                return 2;
            }
            if (g_esp != guest_sp + 4 + test->callee_cleanup ||
                start_sp - native_sp != 8 - test->callee_cleanup ||
                g_ebx != native_ebx || g_esi != native_esi || g_edi != native_edi ||
                (test->address == 0x24E660 && g_eax != native_eax) ||
                memcmp(expected, state, sizeof(expected)) ||
                memcmp(expected_buffers, buffer, sizeof(expected_buffers))) {
                fprintf(stderr, "%08X vector %u differs from native x86\n", test->address, vector);
                ++failures;
            }
        }
    }
    printf("Bink callbacks match the original x86 in %u/16 cases\n", 16 - failures);
    return failures != 0;
}
"""

arrays = []
cases = []
decoder = seed["Cs"](seed["CS_ARCH_X86"], seed["CS_MODE_32"])
decoder.detail = True
for index, (_, address, _, cleanup) in enumerate(seed["CALLBACKS"]):
    data = ", ".join(f"0x{byte:02X}" for byte in originals[address])
    arrays.append(f"static const unsigned char original_{index}[] = {{ {data} }};")
    offsets = [str(i.address - address + i.disp_offset)
               for i in decoder.disasm(originals[address], address)
               if i.disp_size == 4 and any(op.type == X86_OP_MEM and
                                          0x300000 <= op.mem.disp < 0xA20000
                                          for op in i.operands)]
    arrays.append(f"static const unsigned short reloc_{index}[] = {{ {', '.join(offsets)} }};")
    cases.append(f"{{ original_{index}, reloc_{index}, sizeof(original_{index}), "
                 f"_countof(reloc_{index}), 0x{address:08X}, "
                 f"sub_{address:08X}, {cleanup or '0'} }},")

with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    source = work / "callbacks.c"
    source.write_text(HARNESS.replace("LIFTED", "\n".join(bodies.values()))
                      .replace("NATIVE", "\n".join(arrays)).replace("CASES", "\n".join(cases)),
                      encoding="utf-8")
    include = generation
    output = work / "callbacks.exe"
    subprocess.run(
        [os.environ.get("CC", "cl.exe"), "/nologo", "/TC", "/Od", "/Oy-", "/D_CRT_SECURE_NO_WARNINGS",
         "/I" + str(include), str(source), "/Fe:" + str(output)],
        cwd=work, check=True,
    )
    subprocess.run([str(output)], cwd=work, check=True, timeout=15)
