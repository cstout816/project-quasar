/* The swizzled 128x128 overlay on the retained 512x512 Mission 00 surface. */
#include "nv2a_pb_exec.c"

enum { WIDTH = 512, HEIGHT = 512, COLOR = 0x20000, TEXTURE = 0x130000 };
static uint32_t reference[WIDTH * HEIGHT];
static unsigned accepted;

static int submit_blend(const Nv2aTexturedBatch *batch, Nv2aTexturedBatchResult *out)
{
    if (batch->texture_format != 0x06 || !batch->alpha_blend || !batch->linear_filter)
        return 0;
    int result = xbox_vulkan_textured_batch(batch, out);
    if (result)
        ++accepted;
    return result;
}

static int compare_blend_rounding(void)
{
    for (unsigned a = 0; a < 256; ++a) {
        float sa = (float)a / 255.0f;
        float da = 1.0f - sa;
        for (unsigned s = 0; s < 256; ++s) {
            for (unsigned d = 0; d < 256; ++d) {
                float src = (float)s / 255.0f, dst = (float)d / 255.0f;
                float value = src * sa + dst * da;
                uint32_t ref = pack_color((float[4]){value, value, value, value}) & 255u;
                uint32_t exact = (s * a + d * (255u - a) + 127u) / 255u;
                if (ref != exact) {
                    fprintf(stderr, "Blend rounding mismatch %u/%u alpha %u\n", s, d, a);
                    return 0;
                }
            }
        }
    }
    return 1;
}

static void setup(Nv2aVshOutput v[4])
{
    uint8_t *guest = (uint8_t *)xbox_GetMemoryOffset();
    uint32_t rng = 1777;
    for (unsigned i = 0; i < 128 * 128 * 4; i += 4) {
        rng = rng * 1664525u + 1013904223u;
        memcpy(guest + TEXTURE + i, &rng, sizeof(rng));
    }
    s_gpu.rc_seen = 1;
    s_gpu.rc.control = 0x00011101u;
    s_gpu.rc.stage_program = 1;
    s_gpu.rc.color_icw[0] = 0xC4C80000u;
    s_gpu.rc.alpha_icw[0] = 0xD4D81010u;
    s_gpu.rc.color_ocw[0] = s_gpu.rc.alpha_ocw[0] = 0xC0u;
    s_gpu.rc.final0 = 0x200C0000u;
    s_gpu.rc.final1 = 0x00001C80u;
    s_gpu.format = 0x08;
    s_gpu.color_offset = COLOR;
    s_gpu.pitch = WIDTH * 4;
    s_gpu.clip_w = WIDTH;
    s_gpu.clip_h = HEIGHT;
    s_gpu.zpass_enable = 1;
    s_gpu.color_mask = 0x01010101u;
    s_gpu.blend_enable = 1;
    s_gpu.blend_sfactor = 0x302;
    s_gpu.blend_dfactor = 0x303;
    s_gpu.blend_equation = 0x8006;
    s_gpu.texs[0] = (Texture) {
        .valid = 1, .color = 0x06, .width = 128, .height = 128,
        .offset = TEXTURE, .addr_u = 1, .addr_v = 1, .filter = 0x02062000u,
    };
    for (unsigned i = 0; i < 4; ++i) {
        v[i].pos[0] = i & 2 ? WIDTH : 0.0f;
        v[i].pos[1] = i & 1 ? HEIGHT : 0.0f;
        v[i].pos[3] = 1.0f;
        v[i].tex[0][0] = i & 2 ? 64.48f : 57.58f;
        v[i].tex[0][1] = i & 1 ? 32.64f : 25.74f;
        v[i].tex[0][3] = 1.0f;
        v[i].d0[0] = (float)(i + 3) / 6.0f;
        v[i].d0[1] = 0.75f;
        v[i].d0[2] = 0.95f;
        v[i].d0[3] = 0.75f;
    }
}

static uint64_t draw(const Nv2aVshOutput v[4], int gpu)
{
    uint32_t *target = (uint32_t *)((uint8_t *)xbox_GetMemoryOffset() + COLOR);
    for (unsigned i = 0; i < WIDTH * HEIGHT; ++i)
        target[i] = 0x7F8320D3u + 9901u * i;
    s_gpu.xf_pixels = s_gpu.zpass_count = 0;
    nv2a_set_textured_batch_backend(gpu ? submit_blend : NULL);
    uint64_t begin = raster_perf_now();
    raster_xf_triangle(&v[0], &v[1], &v[2]);
    raster_xf_triangle(&v[2], &v[1], &v[3]);
    xf_queue_flush();
    return raster_perf_now() - begin;
}

int main(void)
{
    _putenv("RECOMP_RASTER_THREADS=8");
    if (raster_pool_size() != 8 || !compare_blend_rounding())
        return 1;
    puts("Blend quantization matched all 16,777,216 byte triples");
    HWND window = CreateWindowExA(0, "STATIC", "Mission blend fixture", WS_OVERLAPPEDWINDOW,
                                  0, 0, WIDTH, HEIGHT, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!window || !xbox_vulkan_presenter_start(window, WIDTH, HEIGHT))
        return 2;
    Nv2aVshOutput v[4] = {0};
    setup(v);
    uint8_t *target = (uint8_t *)xbox_GetMemoryOffset() + COLOR;
    uint64_t cpu_ticks = 0, gpu_ticks = 0;
    for (unsigned i = 0; i < 14; ++i) {
        uint64_t cpu = draw(v, 0);
        memcpy(reference, target, sizeof(reference));
        uint64_t count = s_gpu.xf_pixels;
        uint32_t zpass = s_gpu.zpass_count;
        uint64_t gpu = draw(v, 1);
        if (accepted != i + 1 || zpass != WIDTH * HEIGHT + WIDTH
            || count != s_gpu.xf_pixels || zpass != s_gpu.zpass_count
            || memcmp(reference, target, sizeof(reference))) {
            unsigned bad = 0;
            for (unsigned p = 0; p < WIDTH * HEIGHT; ++p) {
                uint32_t actual;
                memcpy(&actual, target + 4u * p, 4);
                if (actual != reference[p] && bad++ < 8)
                    fprintf(stderr, "Pixel %u,%u CPU %08x GPU %08x\n",
                            p % WIDTH, p / WIDTH, reference[p], actual);
            }
            fprintf(stderr, "Draw %u accepted %u Z-pass %u/%u color differences %u\n",
                    i, accepted, zpass, s_gpu.zpass_count, bad);
            return 1;
        }
        if (i >= 2) {
            cpu_ticks += cpu;
            gpu_ticks += gpu;
        }
    }
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    printf("512x512 shared-edge blend, exact color and Z-pass, CPU %.3f ms, Vulkan %.3f ms\n",
           1000.0 * cpu_ticks / (12 * hz.QuadPart), 1000.0 * gpu_ticks / (12 * hz.QuadPart));
    nv2a_set_textured_batch_backend(NULL);
    xbox_vulkan_presenter_stop();
    DestroyWindow(window);
    return 0;
}
