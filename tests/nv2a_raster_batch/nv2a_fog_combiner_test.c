#include "nv2a_combiner.h"
#include <stdio.h>

static uint32_t random_state = 1987;

static uint32_t next_random(void)
{
    random_state = random_state * 1664525u + 1013904223u;
    return random_state;
}

static int compare_program(int two)
{
    Nv2aCombiner rc = {0};
    rc.control = 0x00011102u;
    rc.stage_program = two ? 0x41u : 1;
    rc.final0 = 0x130C0305u;
    rc.final1 = two ? 0x00001380u : 0x00001C80u;
    rc.color_icw[0] = two ? 0xC4C920C1u : 0xC420C120u;
    rc.alpha_icw[0] = two ? 0xD4D930D1u : 0xD430D130u;
    rc.color_ocw[0] = rc.alpha_ocw[0] = 0xD00u;
    rc.color_icw[1] = 0xCDC80000u;
    rc.alpha_icw[1] = 0xDDD81010u;
    rc.color_ocw[1] = rc.alpha_ocw[1] = two ? 0x000100C0u : 0xC0u;
    Nv2aRcFogMode mode = nv2a_rc_fog_mode(&rc);
    if (mode != (two ? NV2A_RC_FOG_TWO_TEXTURES : NV2A_RC_FOG_ONE_TEXTURE))
        return 0;
    for (unsigned i = 0; i < 100000; ++i) {
        float v0[4], v1[4], fog[4], textures[4][4] = {0}, factor[4], expected[4], actual[4];
        rc.factor0[0] = next_random();
        nv2a_rc_unpack(rc.factor0[0], factor);
        nv2a_rc_unpack(next_random(), textures[0]);
        nv2a_rc_unpack(next_random(), textures[1]);
        for (unsigned j = 0; j < 4; ++j) {
            v0[j] = (int)(next_random() >> 23) * (1.0f / 255.0f) - 0.5f;
            v1[j] = (int)(next_random() >> 23) * (1.0f / 255.0f) - 0.5f;
            fog[j] = (int)(next_random() >> 23) * (1.0f / 255.0f) - 0.5f;
        }
        nv2a_rc_eval(&rc, v0, v1, fog, textures, expected);
        nv2a_rc_eval_fog(mode, factor, v0, v1, fog, textures[0], textures[1], actual);
        for (unsigned j = 0; j < 4; ++j) {
            if (actual[j] != expected[j]) {
                printf("Program %u vector %u channel %u: %.9g expected %.9g\n",
                       rc.stage_program, i, j, actual[j], expected[j]);
                return 0;
            }
        }
    }
    rc.color_icw[1] ^= 1u;
    return nv2a_rc_fog_mode(&rc) == NV2A_RC_FOG_GENERIC;
}

int main(void)
{
    if (!compare_program(0) || !compare_program(1))
        return 1;
    puts("PASS 200,000 exact fog combiner vectors and changed-word fallback");
    return 0;
}
