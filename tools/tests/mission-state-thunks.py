"""Compare the installed mission tail jumps against original x86 on Windows."""

import os
import re
import runpy
import subprocess
import tempfile
from pathlib import Path


tool = runpy.run_path(str(Path(__file__).resolve().parents[1] / "Apply-MissionStateThunks.py"))
generation = tool["GEN"]
chunk = (generation / "recomp_0015.c").read_text(encoding="utf-8")
dispatch = (generation / "recomp_dispatch.c").read_text(encoding="utf-8")
lifted, originals, jump_tables = tool["verified_thunks"](
    tool["LOCAL"] / "game_files/default.xbe", dispatch
)
if tool["updated_sources"](chunk, dispatch, lifted) != (chunk, dispatch):
    raise SystemExit("The two mission update thunks are missing from live AOT dispatch")


HARNESS = r"""
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esi, g_edi, g_esp, g_ebp, g_seh_ebp;
static uint32_t lookup_target, expected_target, target_entry_esp;
static uint32_t received_eax, received_ecx, received_this, received_return;

static void state_handler(void)
{
    target_entry_esp = g_esp;
    received_eax = g_eax;
    received_ecx = g_ecx;
    received_this = MEM32(g_esp + 4);
    received_return = MEM32(g_esp);
    g_esp += 8;
    g_eax = lookup_target;
}

recomp_func_t recomp_lookup(uint32_t va)
{
    lookup_target = va;
    return va == expected_target ? state_handler : NULL;
}
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_kernel(uint32_t va) { (void)va; return NULL; }
void recomp_icall_fail_log(uint32_t va) { fprintf(stderr, "Unresolved: %08X\n", va); exit(2); }

LIFTED

#undef esp
#undef eax
#undef ebx
#undef ecx
#undef edx
#undef esi
#undef edi

static uint32_t native_object, native_state, native_this, native_return, native_before, native_after;

__declspec(naked) static void native_state_handler(void)
{
    __asm {
        mov native_object, eax
        mov native_state, ecx
        mov edx, [esp + 4]
        mov native_this, edx
        mov edx, [esp]
        mov native_return, edx
        ret 4
    }
}

static void native_dispatch(void *code, void *object)
{
    __asm {
        mov native_before, esp
        push object
        call code
        mov native_after, esp
        mov esp, native_before
    }
}

NATIVE_ARRAYS

struct TestCase {
    uint32_t address;
    uint32_t table;
    uint32_t targets[5];
    const unsigned char *original;
    size_t size;
    size_t table_displacement;
    void (*lifted)(void);
};
static const struct TestCase cases[] = {
    CASES
};

int main(void)
{
    static unsigned char guest[0x2DE000];
    unsigned char *code = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE,
                                      PAGE_EXECUTE_READWRITE);
    const uint32_t object = 0x1000, stack = 0x2100, return_address = 0xABCD1234;
    unsigned passed = 0;
    if (!code)
        return 2;
    g_xbox_mem_offset = (ptrdiff_t)guest;
    for (unsigned i = 0; i < _countof(cases); ++i) {
        const struct TestCase *test = &cases[i];
        uint32_t native_table[5];
        for (unsigned j = 0; j < _countof(native_table); ++j)
            native_table[j] = (uint32_t)(uintptr_t)native_state_handler;
        uint32_t native_table_address = (uint32_t)(uintptr_t)native_table;
        memcpy(code, test->original, test->size);
        memcpy(code + test->table_displacement, &native_table_address, sizeof(native_table_address));
        FlushInstructionCache(GetCurrentProcess(), code, test->size);
        memcpy(guest + test->table, test->targets, sizeof(test->targets));
        for (unsigned state = 0; state < _countof(test->targets); ++state) {
            guest[object + 0x15E] = (unsigned char)state;
            native_dispatch(code, guest + object);
            MEM32(stack) = return_address;
            MEM32(stack + 4) = object;
            g_esp = stack;
            expected_target = test->targets[state];
            lookup_target = 0;
            test->lifted();
            if (lookup_target != expected_target || g_eax != expected_target
                || received_eax != (uint32_t)(native_object - (uintptr_t)guest)
                || received_ecx != native_state || native_state != state
                || received_this != (uint32_t)(native_this - (uintptr_t)guest)
                || !native_return || received_return != return_address
                || target_entry_esp != stack || g_esp != stack + 8
                || native_before != native_after) {
                fprintf(stderr, "%08X state %u differs from original x86\n", test->address, state);
                return 1;
            }
            ++passed;
        }
    }
    VirtualFree(code, 0, MEM_RELEASE);
    printf("Mission update thunks match x86 tail dispatch and stack cleanup in %u/10 cases\n", passed);
    return 0;
}
"""


arrays = []
cases = []
live_bodies = []
for address, table, _ in tool["THUNKS"]:
    raw, offset = originals[address]
    body = re.search(rf"^void sub_{address:08X}\(void\)\n\{{.*?^\}}", chunk, re.M | re.S)
    if body is None or body[0] not in lifted[address]:
        raise SystemExit(f"Unexpected installed body at {address:08X}")
    live_bodies.append(body[0])
    name = f"original_{address:08X}"
    arrays.append(f"static const unsigned char {name}[] = {{ {', '.join(map(str, raw))} }};")
    targets = ", ".join(f"0x{target:08X}" for target in jump_tables[address])
    cases.append(f"{{ 0x{address:08X}, 0x{table:08X}, {{ {targets} }}, "
                 f"{name}, sizeof({name}), {offset}, sub_{address:08X} }},")

with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    source = work / "mission_thunks.c"
    source.write_text(HARNESS.replace("LIFTED", "\n".join(live_bodies))
                      .replace("NATIVE_ARRAYS", "\n".join(arrays))
                      .replace("CASES", "\n".join(cases)), encoding="utf-8")
    executable = work / "mission_thunks.exe"
    subprocess.run([os.environ.get("CC", "cl.exe"), "/nologo", "/TC", "/std:c11",
                    "/Od", "/Oy-", "/I" + str(generation), str(source),
                    "/Fe:" + str(executable)], cwd=work, check=True)
    subprocess.run([str(executable)], cwd=work, check=True, timeout=15)
