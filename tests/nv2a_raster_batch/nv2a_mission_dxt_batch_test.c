/* A workload shaped by q012's large sampler-only Mission 00 bucket. */
#include "nv2a_pb_exec.c"

enum { WIDTH = 640, HEIGHT = 480, TRIANGLES = 612, COLOR = 0x10000, TEXTURE = 0x160000 };
static Nv2aVshOutput vertices[TRIANGLES][3];
static uint8_t color_reference[WIDTH * HEIGHT * 4];
static float depth_reference[NV_ZBUF_W * HEIGHT];
static unsigned accepted;

static int submit_vulkan(const Nv2aTexturedBatch *batch, Nv2aTexturedBatchResult *result)
{
    int status = xbox_vulkan_textured_batch(batch, result);
    if (status)
        ++accepted;
    return status;
}

static void setup(void)
{
    uint8_t *guest = (uint8_t *)xbox_GetMemoryOffset();
    uint32_t rng = 4723;
    for (unsigned i = 0; i < 1024 * 512 / 2; i += 4) {
        rng = rng * 1664525u + 1013904223u;
        memcpy(guest + TEXTURE + i, &rng, sizeof(rng));
    }
    s_gpu.rc_seen = 1;
    s_gpu.rc.control = 0x00011102u;
    s_gpu.rc.stage_program = 1;
    s_gpu.rc.color_icw[0] = 0xC420C120u;
    s_gpu.rc.alpha_icw[0] = 0xD430D130u;
    s_gpu.rc.color_ocw[0] = s_gpu.rc.alpha_ocw[0] = 0xD00u;
    s_gpu.rc.color_icw[1] = 0xCDC80000u;
    s_gpu.rc.alpha_icw[1] = 0xDDD81010u;
    s_gpu.rc.color_ocw[1] = s_gpu.rc.alpha_ocw[1] = 0xC0u;
    s_gpu.rc.final0 = 0x130C0305u;
    s_gpu.rc.final1 = 0x00001C80u;
    s_gpu.rc.factor0[0] = 0x48226820u;
    s_gpu.fog_color = 0xFF677894u;
    s_gpu.fog_enable = 1;
    s_gpu.fog_param[0] = s_gpu.fog_param[1] = 1.0f;
    s_gpu.format = 0x28;
    s_gpu.color_offset = COLOR;
    s_gpu.zeta_offset = 0x1A0000;
    s_gpu.pitch = WIDTH * 4;
    s_gpu.clip_w = WIDTH;
    s_gpu.clip_h = HEIGHT;
    s_gpu.depth_test = s_gpu.depth_mask = s_gpu.zpass_enable = 1;
    s_gpu.depth_func = 0x203;
    s_gpu.color_mask = 0x01010101u;
    s_gpu.texs[0] = (Texture) {
        .valid = 1, .color = 0x0C, .width = 1024, .height = 512,
        .offset = TEXTURE, .addr_u = 3, .addr_v = 3, .filter = 0x02042000u,
    };
    for (unsigned i = 0; i < TRIANGLES; ++i) {
        unsigned x = (i * 1417u) % (WIDTH - 12);
        unsigned y = (i * 2437u) % (HEIGHT - 12);
        unsigned w = 19 + i % 20, h = 21 + (i * 11u) % 21;
        for (unsigned j = 0; j < 3; ++j) {
            Nv2aVshOutput *v = &vertices[i][j];
            v->pos[0] = (float)(x + (j == 2 ? w : 0)) + 0.25f;
            v->pos[1] = (float)(y + (j == 1 ? h : 0)) + 0.25f;
            v->pos[2] = (float)(16776000 + (i * 7u + j * 11u) % 600u);
            v->pos[3] = 1.0f + j * 0.125f;
            v->tex[0][0] = (float)((i * 37u + j * 192u) % 1048u) / 1024.0f;
            v->tex[0][1] = (float)((i * 17u + j * 96u) % 538u) / 512.0f;
            v->tex[0][3] = 1.0f;
            v->fog[0] = 0.25f + 0.0625f * (i % 8);
            for (unsigned k = 0; k < 4; ++k) {
                v->d0[k] = (float)((i + k * 73u + j * 31u) % 258) / 255.0f;
                v->d1[k] = (float)((i + k * 41u + j * 21u) % 128) / 255.0f;
            }
        }
    }
}

static uint64_t draw(int gpu, uint64_t *area)
{
    uint8_t *guest = (uint8_t *)xbox_GetMemoryOffset();
    float *depth = zbuf_current(1);
    memset(guest + COLOR, 0x59, sizeof(color_reference));
    for (unsigned i = 0; i < NV_ZBUF_W * HEIGHT; ++i)
        depth[i] = i % 5 ? 16776700.0f : 16775800.0f;
    s_gpu.xf_pixels = s_gpu.xf_depth_fail = s_gpu.pixel_max = s_gpu.zpass_count = 0;
    nv2a_set_textured_batch_backend(gpu ? submit_vulkan : NULL);
    uint64_t start = raster_perf_now();
    for (unsigned i = 0; i < TRIANGLES; ++i)
        raster_xf_triangle(&vertices[i][0], &vertices[i][1], &vertices[i][2]);
    *area = s_xf_queue_area;
    xf_queue_flush();
    return raster_perf_now() - start;
}

int main(void)
{
    _putenv("RECOMP_RASTER_THREADS=8");
    if (raster_pool_size() != 8)
        return 1;
    HWND window = CreateWindowExA(0, "STATIC", "Mission DXT fixture", WS_OVERLAPPEDWINDOW,
                                  0, 0, WIDTH, HEIGHT, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!window || !xbox_vulkan_presenter_start(window, WIDTH, HEIGHT))
        return 2;
    setup();
    uint8_t *guest = (uint8_t *)xbox_GetMemoryOffset();
    uint64_t cpu_ticks = 0, gpu_ticks = 0;
    for (unsigned i = 0; i < 14; ++i) {
        uint64_t cpu_area, gpu_area, cpu = draw(0, &cpu_area);
        memcpy(color_reference, guest + COLOR, sizeof(color_reference));
        memcpy(depth_reference, zbuf_current(0), sizeof(depth_reference));
        uint64_t pixels = s_gpu.xf_pixels, rejected = s_gpu.xf_depth_fail;
        uint32_t zpass = s_gpu.zpass_count, max = s_gpu.pixel_max;
        uint64_t gpu = draw(1, &gpu_area);
        if (accepted != i + 1 || cpu_area != gpu_area || !pixels || !rejected
            || pixels != s_gpu.xf_pixels || rejected != s_gpu.xf_depth_fail
            || zpass != s_gpu.zpass_count || ((max ^ s_gpu.pixel_max) & 0x00FFFFFFu)
            || memcmp(guest + COLOR, color_reference, sizeof(color_reference))
            || memcmp(zbuf_current(0), depth_reference, sizeof(depth_reference))) {
            unsigned bad_color = 0, bad_depth = 0;
            for (unsigned p = 0; p < WIDTH * HEIGHT; ++p) {
                uint32_t a, b;
                memcpy(&a, color_reference + 4u * p, 4);
                memcpy(&b, guest + COLOR + 4u * p, 4);
                if (a != b && bad_color++ < 8)
                    fprintf(stderr, "Color %u,%u: CPU %08x Vulkan %08x\n", p % WIDTH, p / WIDTH, a, b);
            }
            for (unsigned p = 0; p < NV_ZBUF_W * HEIGHT; ++p)
                bad_depth += zbuf_current(0)[p] != depth_reference[p];
            fprintf(stderr, "Batch %u: accepted=%u area=%llu pixels=%llu/%llu "
                    "depth rejects=%llu/%llu zpass=%u/%u RGB=%08x/%08x "
                    "differing color=%u depth=%u\n",
                    i, accepted, (unsigned long long)cpu_area, (unsigned long long)pixels,
                    (unsigned long long)s_gpu.xf_pixels, (unsigned long long)rejected,
                    (unsigned long long)s_gpu.xf_depth_fail, zpass, s_gpu.zpass_count,
                    max, s_gpu.pixel_max, bad_color, bad_depth);
            LARGE_INTEGER hz;
            QueryPerformanceFrequency(&hz);
            fprintf(stderr, "First inclusive timings CPU %.3f ms, Vulkan %.3f ms\n",
                    1000.0 * cpu / hz.QuadPart, 1000.0 * gpu / hz.QuadPart);
            return 1;
        }
        if (i >= 2) {
            cpu_ticks += cpu;
            gpu_ticks += gpu;
        }
        if (!i)
            printf("Mission-shaped group: %u triangles / %llu bbox pixels\n",
                   TRIANGLES, (unsigned long long)cpu_area);
    }
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    printf("Full executor and presenter mean: CPU %.3f ms, Vulkan %.3f ms. Exact outputs.\n",
           1000.0 * cpu_ticks / (12 * hz.QuadPart), 1000.0 * gpu_ticks / (12 * hz.QuadPart));
    nv2a_set_textured_batch_backend(NULL);
    xbox_vulkan_presenter_stop();
    DestroyWindow(window);
    return 0;
}
