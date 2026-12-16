/* nv2a_vsh_run4 against nv2a_vsh_run: random programs, constants and inputs
 * (with signed zeros, infinities, NaNs and relative addressing). Every output
 * component of every lane must match the scalar interpreter bit for bit; a NaN
 * only has to be a NaN (see same_bits). */
#include "nv2a_vsh_interp.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>

static uint32_t s_seed = 12345u;
static uint32_t rnd(void) { s_seed = s_seed * 1664525u + 1013904223u; return s_seed ^ (s_seed >> 15); }

static float special(void)
{
    static const float k[] = {0.0f, -0.0f, 1.0f, -1.0f, 0.5f, 2.0f, 1e-30f, 1e30f};
    uint32_t r = rnd() % 64;
    if (r == 0) return INFINITY;
    if (r == 1) return -INFINITY;
    if (r == 2) return NAN;
    if (r < 12) return k[r % 8];
    return ((float)(rnd() % 20001) - 10000.0f) / 1000.0f;
}

/* Bit for bit, except that any NaN equals any NaN: x86 returns the first
 * NaN operand, and the compiler may swap a commutative scalar op's operands,
 * so only the NaN's sign/payload can differ. */
static int same_bits(const Nv2aVshOutput *a, const Nv2aVshOutput *b)
{
    const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b;
    for (size_t k = 0; k < sizeof(Nv2aVshOutput) / 4; ++k) {
        int xn = (x[k] & 0x7F800000u) == 0x7F800000u && (x[k] & 0x007FFFFFu);
        int yn = (y[k] & 0x7F800000u) == 0x7F800000u && (y[k] & 0x007FFFFFu);
        if (xn != yn || (!xn && x[k] != y[k]))
            return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    int programs = argc > 1 ? atoi(argv[1]) : 4000;
    unsigned long long compared = 0, bad = 0;
    static Nv2aVshInputs in[4];
    Nv2aVshOutput scalar[4], batch[4];
    const Nv2aVshInputs *ip[4] = {&in[0], &in[1], &in[2], &in[3]};
    Nv2aVshOutput *op[4] = {&batch[0], &batch[1], &batch[2], &batch[3]};
    clock_t t0;
    double t_scalar = 0, t_batch = 0;

    for (int p = 0; p < programs; ++p) {
        int len = getenv("VSH_LEN") ? atoi(getenv("VSH_LEN")) : 1 + (int)(rnd() % 24);
        uint32_t last[4] = {0};
        for (int i = 0; i < NV2A_VSH_CONSTANTS; ++i) {
            float v[4] = {special(), special(), special(), special()};
            /* Some constants small integers, for ARL-relative reads. */
            if (rnd() % 4 == 0) v[0] = (float)((int)(rnd() % 9) - 4);
            nv2a_vsh_set_constant((uint32_t)i, v);
        }
        for (int s = 0; s < len; ++s) {
            uint32_t w[4] = {0, rnd(), rnd(), rnd()};
            w[3] &= ~1u;                         /* final only on the last */
            if (s == len - 1) w[3] |= 1u;
            if (rnd() % 3) w[1] = (w[1] & ~(0xFFu << 13)) | ((rnd() % NV2A_VSH_CONSTANTS) << 13);
            nv2a_vsh_set_instruction((uint32_t)s, w);
            memcpy(last, w, sizeof last);
        }
        nv2a_vsh_set_start_slot(1);
        nv2a_vsh_set_start_slot(0);
        if (!nv2a_vsh_batch_ok())
            continue;
        for (int l = 0; l < 4; ++l)
            for (int a = 0; a < NV2A_VSH_INPUTS; ++a)
                for (int c = 0; c < 4; ++c)
                    in[l][a][c] = special();
        int n = 1 + (int)(rnd() % 4);
        memset(scalar, 0xCD, sizeof scalar);
        memset(batch, 0xCD, sizeof batch);
        for (int l = 0; l < n; ++l)
            if (!nv2a_vsh_run((const float (*)[4])in[l], &scalar[l])) {
                fprintf(stderr, "scalar run failed\n");
                return 1;
            }
        if (!nv2a_vsh_run4(ip, op, n)) {
            fprintf(stderr, "batch run failed\n");
            return 1;
        }
        for (int l = 0; l < n; ++l) {
            compared += sizeof(Nv2aVshOutput) / 4;
            if (!same_bits(&scalar[l], &batch[l])) {
                const uint32_t *a = (const uint32_t *)&scalar[l], *b = (const uint32_t *)&batch[l];
                if (bad < 2 && getenv("VSH_DUMP_BAD"))
                    for (int q = 0; q < len; ++q) {
                        fprintf(stderr, "  slot %d\n", q);
                    }
                if (getenv("VSH_LEN"))
                    fprintf(stderr, "words %08X %08X %08X mac %u ilu %u from_ilu %u omask %X\n", last[1], last[2], last[3], (last[1] >> 21) & 15,
                            (last[1] >> 25) & 7, (last[3] >> 2) & 1, (last[3] >> 12) & 15);
                if (bad < 5 || getenv("VSH_LEN"))
                    for (int k = 0; k < (int)(sizeof(Nv2aVshOutput) / 4); ++k)
                        if (a[k] != b[k])
                            fprintf(stderr, "program %d lane %d word %d: scalar %08X batch %08X\n",
                                    p, l, k, a[k], b[k]);
                bad++;
            }
        }
    }

    /* Throughput on a typical transform: 4x4 matrix, fog and two texcoords. */
    {
        static const uint32_t prog[][4] = {
            /* dp4 oPos.x..w, mov oD0, mov oT0, mov oT1, final */
            {0, 0x00E0001B, 0x0836106C, 0x2070F800},
            {0, 0x00E0201B, 0x0836106C, 0x2070F400},
            {0, 0x00E0401B, 0x0836106C, 0x2070F200},
            {0, 0x00E0601B, 0x0836106C, 0x2070F100},
            {0, 0x0020061B, 0x0836106C, 0x2070F818},
            {0, 0x0020001B, 0x0836106C, 0x2070F848},
            {0, 0x0020001B, 0x0836106C, 0x2070F851},
        };
        static Nv2aVshInputs many[4096];
        static Nv2aVshOutput res[4096];
        int len = (int)(sizeof prog / sizeof prog[0]);
        for (int s = 0; s < len; ++s)
            nv2a_vsh_set_instruction((uint32_t)s, prog[s]);
        nv2a_vsh_set_start_slot(1);
        nv2a_vsh_set_start_slot(0);
        for (int i = 0; i < 4096; ++i)
            for (int a = 0; a < NV2A_VSH_INPUTS; ++a)
                for (int c = 0; c < 4; ++c)
                    many[i][a][c] = special();
        for (int rep = 0; rep < 2; ++rep) {
            t0 = clock();
            for (int k = 0; k < 50; ++k)
                for (int i = 0; i < 4096; ++i)
                    nv2a_vsh_run((const float (*)[4])many[i], &res[i]);
            t_scalar = (double)(clock() - t0) / CLOCKS_PER_SEC;
            t0 = clock();
            for (int k = 0; k < 50; ++k)
                for (int i = 0; i < 4096; i += 4) {
                    const Nv2aVshInputs *bi[4] = {&many[i], &many[i + 1], &many[i + 2], &many[i + 3]};
                    Nv2aVshOutput *bo[4] = {&res[i], &res[i + 1], &res[i + 2], &res[i + 3]};
                    nv2a_vsh_run4(bi, bo, 4);
                }
            t_batch = (double)(clock() - t0) / CLOCKS_PER_SEC;
        }
        printf("204800 vertices, 7-instruction program: scalar %.1f ns/vertex, batch %.1f ns/vertex\n",
               t_scalar * 1e9 / 204800.0, t_batch * 1e9 / 204800.0);
    }
    printf("%llu output words compared, %llu vertices differ\n", compared, bad);
    puts(bad ? "MISMATCH" : "nv2a_vsh_run4 matches nv2a_vsh_run");
    return bad ? 1 : 0;
}
