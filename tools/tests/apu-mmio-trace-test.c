#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <windows.h>

#include "apu.h"

struct MCPXAPUState { unsigned reads; };
extern MCPXAPUState *g_apu_state;
extern bool apu_hook_handle_mmio(PCONTEXT context, uintptr_t fault_address,
                                 uint32_t guest_address, int is_write);

static unsigned environment_reads;
static bool enable_trace;

/* The production source is compiled with getenv mapped to this probe. */
char *fixture_getenv(const char *name)
{
    (void)name;
    ++environment_reads;
    return enable_trace ? "1" : NULL;
}

uint64_t mcpx_apu_mmio_read(MCPXAPUState *state, uint64_t address, unsigned size)
{
    ++state->reads;
    return address == 0x100 && size == 4 ? 0x12345678 : 0;
}

void mcpx_apu_mmio_write(MCPXAPUState *state, uint64_t address,
                        uint64_t value, unsigned size)
{
    (void)state;
    (void)address;
    (void)value;
    (void)size;
}

static int test_mmio_read(unsigned expected_reads)
{
    static const uint8_t mov_eax_from_rax[] = { 0x8B, 0x00 };
    CONTEXT context = {0};
    MCPXAPUState state = {0};
    g_apu_state = &state;
    context.Rip = (uintptr_t)mov_eax_from_rax;
    context.Rax = 0xFE800100;

    if (!apu_hook_handle_mmio(&context, context.Rax, 0xFE800100, 0) ||
        context.Rax != 0x12345678 ||
        context.Rip != (uintptr_t)(mov_eax_from_rax + sizeof mov_eax_from_rax) ||
        state.reads != expected_reads) {
        fprintf(stderr, "The production MMIO handler did not complete the expected read.\n");
        return 2;
    }
    if (environment_reads != 0) {
        fprintf(stderr, "The production MMIO fault handler fetched the CRT environment %u time(s).\n",
                environment_reads);
        return 1;
    }
    return 0;
}

int main(void)
{
    int result = test_mmio_read(1);
    if (result) return result;

#ifndef SB_TEST_NO_STARTUP_SETUP
    enable_trace = true;
    apu_hook_configure_trace();
    if (environment_reads != 1) {
        fprintf(stderr, "Startup did not fetch the trace setting exactly once.\n");
        return 3;
    }
    environment_reads = 0;
    enable_trace = false;
    result = test_mmio_read(2);
    if (result) return result;
#endif
    puts("APU MMIO reads use the startup trace option without querying the CRT environment at fault time.");
    return 0;
}
