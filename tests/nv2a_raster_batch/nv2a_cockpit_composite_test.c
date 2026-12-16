/* Use the real programmable triangle queue and eight-worker rasterizer. */
#include "nv2a_pb_exec.c"

#if defined(TEST_VULKAN_COMPOSITE)
static unsigned accepted;
static int submit_composite(const Nv2aTexturedBatch *batch, Nv2aTexturedBatchResult *out)
{
    if (!batch->composite_textures[0].data || !batch->composite_textures[1].data)
        return 0;
    int result = xbox_vulkan_textured_batch(batch, out);
    accepted += result != 0;
    return result;
}
#endif

static const Nv2aCombiner cockpit_program = {
    .color_icw = {0xD9C80000u, 0x39C90000u, 0xCC20CD20u, 0xC120CD20u,
                  0xCDCD0000u, 0xCDCD20CAu, 0xCDCD0000u, 0xCC20CD20u},
    .color_ocw = {0xC0u, 0xD0u, 0x10D00u, 0xD00u, 0xD0u, 0xD00u, 0x320C0u, 0x30C00u},
    .factor0 = {0, 0, 0, 0xFF666666u},
    .final0 = 0x200C0000u, .final1 = 0x00002080u,
    .control = 0x00011108u, .stage_program = 0x421u,
};

static uint32_t random_state = 1987;

static uint32_t next_random(void)
{
    random_state = random_state * 1664525u + 1013904223u;
    return random_state;
}

static int compare_evaluator(void)
{
    Nv2aCombiner rc = cockpit_program;
    if (!nv2a_rc_is_cockpit_composite(&rc))
        return 0;
    for (unsigned i = 0; i < 100000; ++i) {
        float factor[4], t[4][4], reference[4], actual[4];
        const float unused[4] = {0};
        rc.factor0[3] = next_random();
        nv2a_rc_unpack(rc.factor0[3], factor);
        for (unsigned st = 0; st < 4; ++st)
            nv2a_rc_unpack(next_random(), t[st]);
        nv2a_rc_eval(&rc, unused, unused, unused, (const float (*)[4])t, reference);
        nv2a_rc_eval_cockpit_composite(factor, (const float (*)[4])t, actual);
        for (unsigned j = 0; j < 4; ++j) {
            if (actual[j] != reference[j]) {
                fprintf(stderr, "combiner sample %u channel %u: %.9g versus %.9g\n",
                        i, j, actual[j], reference[j]);
                return 0;
            }
        }
    }
    rc.color_ocw[6] ^= 2;
    return !nv2a_rc_is_cockpit_composite(&rc);
}

static uint64_t draw_quad(const Nv2aVshOutput *v, unsigned width, int reference,
                          uint32_t *out, uint32_t *zpass)
{
    uint8_t *guest = (uint8_t *)xbox_GetMemoryOffset();
    size_t surface_bytes = (size_t)width * width * sizeof(uint32_t);
    memset(guest + s_gpu.color_offset, 0x37, surface_bytes);
#if defined(TEST_VULKAN_COMPOSITE)
    nv2a_set_textured_batch_backend(reference ? NULL : submit_composite);
#else
    /* Discarded alpha output. This rejects the exact gate without changing
     * any generic operation that can write a register or affect the result. */
    s_gpu.rc.alpha_ocw[0] = reference ? 0x80000000u : 0;
#endif
    s_gpu.zpass_count = 0;
    uint64_t start = raster_perf_now();
    raster_xf_triangle(&v[0], &v[1], &v[2]);
    raster_xf_triangle(&v[2], &v[1], &v[3]);
    xf_queue_flush();
    uint64_t ticks = raster_perf_now() - start;
    memcpy(out, guest + s_gpu.color_offset, surface_bytes);
    *zpass = s_gpu.zpass_count;
    return ticks;
}

static int compare_draws(unsigned width, unsigned overlay, unsigned noise, float bottom)
{
    uint8_t *guest = (uint8_t *)xbox_GetMemoryOffset();
    const unsigned sizes[] = {width, overlay, noise};
    const unsigned offsets[] = {0x000000, 0x100000, 0x130000};
    static uint32_t reference[512 * 512], candidate[512 * 512];
    Nv2aVshOutput v[4] = {0};
    memset(&s_gpu, 0, sizeof(s_gpu));
    s_gpu.rc = cockpit_program;
    s_gpu.rc_seen = s_gpu.zpass_enable = 1;
    s_gpu.color_mask = 0x01010101u;
    s_gpu.color_offset = 0x140000u;
    s_gpu.pitch = width * 4u;
    s_gpu.clip_w = s_gpu.clip_h = width;
    s_gpu.format = 0x8;
    for (unsigned st = 0; st < 3; ++st) {
        unsigned size = sizes[st];
        s_gpu.texs[st] = (Texture) {
            .valid = 1, .color = 0x12u, .width = size, .height = size, .pitch = size * 4u,
            .offset = offsets[st], .addr_u = st == 1 ? 4 : 3, .addr_v = st == 2 ? 1 : 3,
            .filter = st == 0 ? 0x02062000u : 0x02022000u,
        };
        s_gpu.texs[st].pitch += st ? 16u : 0u;
        for (unsigned y = 0; y < size; ++y) {
            for (unsigned x = 0; x < size; ++x) {
                uint32_t value = next_random();
                memcpy(guest + offsets[st] + y * s_gpu.texs[st].pitch + x * sizeof(value),
                       &value, sizeof(value));
            }
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        v[i].pos[0] = i & 2u ? (float)width : 0.0f;
        v[i].pos[1] = i & 1u ? bottom : 0.0f;
        v[i].pos[3] = 1.0f;
#if defined(TEST_VULKAN_COMPOSITE)
        if (!getenv("QUASAR_TEST_COMPOSITE_AFFINE"))
            v[i].pos[3] += i * 0.125f;
#endif
        for (unsigned st = 0; st < 3; ++st) {
            v[i].tex[st][0] = (i & 2u ? (float)sizes[st] : 0.0f) - st * 0.3f;
            v[i].tex[st][1] = (i & 1u ? (float)sizes[st] : 0.0f) + st * 0.2f;
            v[i].tex[st][3] = 1.0f;
#if defined(TEST_VULKAN_COMPOSITE)
            if (!getenv("QUASAR_TEST_COMPOSITE_AFFINE"))
                v[i].tex[st][3] += (i + st) * 0.0625f;
#endif
        }
    }
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    uint64_t reference_ticks = 0, candidate_ticks = 0;
    for (unsigned i = 0; i < 14; ++i) {
        uint32_t reference_zpass = 0, candidate_zpass = 0;
        uint64_t a, b;
        if (i & 1) {
            b = draw_quad(v, width, 0, candidate, &candidate_zpass);
            a = draw_quad(v, width, 1, reference, &reference_zpass);
        } else {
            a = draw_quad(v, width, 1, reference, &reference_zpass);
            b = draw_quad(v, width, 0, candidate, &candidate_zpass);
        }
        if (!reference_zpass || reference_zpass != candidate_zpass
            || memcmp(reference, candidate, (size_t)width * width * sizeof(uint32_t))) {
            fprintf(stderr, "mismatch width=%u run=%u zpass=%u/%u\n",
                    width, i, reference_zpass, candidate_zpass);
            unsigned differences = 0, max_delta = 0;
            for (unsigned p = 0; p < width * width; ++p) {
                if (reference[p] != candidate[p]) {
                    if (differences++ < 5)
                        fprintf(stderr, "Pixel %u,%u CPU %08x candidate %08x\n",
                                p % width, p / width, reference[p], candidate[p]);
                    for (unsigned shift = 0; shift <= 24; shift += 8) {
                        unsigned a = (reference[p] >> shift) & 255u;
                        unsigned b = (candidate[p] >> shift) & 255u;
                        unsigned delta = a > b ? a - b : b - a;
                        if (delta > max_delta)
                            max_delta = delta;
                    }
                }
            }
            fprintf(stderr, "%u different pixels, maximum channel delta %u\n",
                    differences, max_delta);
            return 0;
        }
#if defined(TEST_VULKAN_COMPOSITE)
        if (accepted != (width == 512 ? i + 1 : 14u)) {
            fprintf(stderr, "Unexpected Vulkan acceptance count %u at %ux%u run %u\n",
                    accepted, width, width, i);
            return 0;
        }
#endif
        if (i >= 2) {
            reference_ticks += a;
            candidate_ticks += b;
        }
    }
    double ms_per_tick = 1000.0 / (12.0 * frequency.QuadPart);
    printf("%ux%u: exact color and Z-pass across 14 pairs, mean %.3f to %.3f ms\n",
           width, width, reference_ticks * ms_per_tick, candidate_ticks * ms_per_tick);
#if defined(TEST_VULKAN_COMPOSITE)
    if (width == 512) {
        unsigned prior = accepted;
        uint32_t reference_zpass, candidate_zpass;
        /* Change the third stage to point filtering. This must stay on
         * the CPU even though both of the earlier stages still qualify. */
        s_gpu.texs[2].filter = 0x01012000u;
        draw_quad(v, width, 1, reference, &reference_zpass);
        draw_quad(v, width, 0, candidate, &candidate_zpass);
        if (accepted != prior || candidate_zpass != reference_zpass
            || memcmp(reference, candidate, (size_t)width * width * sizeof(uint32_t)))
            return 0;
        puts("Unsupported third-stage sampler used exact CPU fallback");
    }
#endif
    return 1;
}

int main(void)
{
    _putenv("RECOMP_RASTER_THREADS=8");
    if (raster_pool_size() != 8 || !compare_evaluator())
        return 1;
    puts("100,000 exact combiner vectors and changed-word fallback passed");
#if defined(TEST_VULKAN_COMPOSITE)
    HWND window = CreateWindowExA(0, "STATIC", "Mission composite fixture", WS_OVERLAPPEDWINDOW,
                                  0, 0, 512, 512, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!window || !xbox_vulkan_presenter_start(window, 512, 512))
        return 2;
#endif
    int matched = compare_draws(512, 200, 20, 422.4f) && compare_draws(256, 64, 6, 256.0f);
#if defined(TEST_VULKAN_COMPOSITE)
    nv2a_set_textured_batch_backend(NULL);
    xbox_vulkan_presenter_stop();
    DestroyWindow(window);
#endif
    return matched ? 0 : 1;
}
