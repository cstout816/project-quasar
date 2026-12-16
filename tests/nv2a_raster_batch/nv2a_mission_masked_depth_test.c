/* Compare the scalar and SIMD paths through the eight-worker queue. */
#include "nv2a_pb_exec.c"

enum { TARGET_SIZE = 512, BATCHES = 48, TRIANGLES = 96 };
static Nv2aVshOutput geometry[BATCHES][TRIANGLES][3];
static float expected_depth[TARGET_SIZE * NV_ZBUF_W];

static void prepare_geometry(void)
{
    uint32_t rng = 7232;
    for (unsigned i = 0; i < BATCHES; ++i) {
        for (unsigned j = 0; j < TRIANGLES; ++j) {
            rng = rng * 1664525u + 1013904223u;
            float x = (float)((rng >> 16) % TARGET_SIZE) - 6.25f;
            rng = rng * 1664525u + 1013904223u;
            float y = (float)((rng >> 16) % TARGET_SIZE) - 5.75f;
            float w = 1.0f + (float)(j % 33);
            float h = 2.0f + (float)((j * 7u) % 31);
            Nv2aVshOutput *v = geometry[i][j];
            float z = (float)(16775000 + ((i * 11u + j * 17u) % 600));
            v[0].pos[0] = x;
            v[0].pos[1] = y;
            v[1].pos[0] = x + (j & 1 ? w : 0.0f);
            v[1].pos[1] = y + (j & 1 ? 0.0f : h);
            v[2].pos[0] = x + (j & 1 ? 0.0f : w);
            v[2].pos[1] = y + (j & 1 ? h : 0.0f);
            for (unsigned k = 0; k < 3; ++k) {
                v[k].pos[2] = z + (float)(13 * k);
                v[k].pos[3] = 1.0f;
            }
        }
    }
}

static uint64_t draw(int scalar, float *depth)
{
    s_xf_disable_masked_depth_simd = scalar;
    s_gpu.zpass_count = 0;
    s_gpu.xf_depth_fail = 0;
    s_gpu.xf_pixels = 0;
    for (unsigned i = 0; i < TARGET_SIZE * NV_ZBUF_W; ++i)
        depth[i] = 16775250.0f + (float)(i % 600);
    uint64_t begin = raster_perf_now();
    for (unsigned i = 0; i < BATCHES; ++i) {
        for (unsigned j = 0; j < TRIANGLES; ++j) {
            const Nv2aVshOutput *v = geometry[i][j];
            raster_xf_triangle(&v[0], &v[1], &v[2]);
        }
        xf_queue_flush();
    }
    return raster_perf_now() - begin;
}

int main(void)
{
    _putenv("RECOMP_RASTER_THREADS=8");
    if (raster_pool_size() != 8)
        return 1;
    s_gpu.format = 0x28;
    s_gpu.color_offset = 0x10000;
    s_gpu.pitch = TARGET_SIZE * 4;
    s_gpu.clip_w = s_gpu.clip_h = TARGET_SIZE;
    s_gpu.zeta_offset = 0x120000;
    s_gpu.depth_test = s_gpu.depth_mask = s_gpu.zpass_enable = 1;
    s_gpu.depth_func = 0x203;
    float *depth = zbuf_current(1);
    if (!depth)
        return 1;
    prepare_geometry();
    uint64_t ticks[2] = {0, 0};
    uint64_t failures = 0;
    uint32_t passes = 0;
    for (unsigned pair = 0; pair < 14; ++pair) {
        for (unsigned pass = 0; pass < 2; ++pass) {
            int scalar = pass ^ (pair & 1);
            uint64_t spent = draw(scalar, depth);
            if (pair >= 2)
                ticks[scalar] += spent;
            if (!pass) {
                memcpy(expected_depth, depth, sizeof(expected_depth));
                failures = s_gpu.xf_depth_fail;
                passes = s_gpu.zpass_count;
            } else if (!passes || !failures || s_gpu.xf_pixels
                       || passes != s_gpu.zpass_count || failures != s_gpu.xf_depth_fail
                       || memcmp(expected_depth, depth, sizeof(expected_depth))) {
                fprintf(stderr, "Masked depth mismatch at pair %u, Z-pass %u/%u, rejects %llu/%llu\n",
                        pair, passes, s_gpu.zpass_count, (unsigned long long)failures,
                        (unsigned long long)s_gpu.xf_depth_fail);
                return 1;
            }
        }
    }
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    printf("Masked depth exact, %u triangles, %u Z-pass, %llu rejects, scalar %.3f ms, SIMD %.3f ms\n",
           BATCHES * TRIANGLES, passes, (unsigned long long)failures,
           1000.0 * ticks[1] / (12 * hz.QuadPart), 1000.0 * ticks[0] / (12 * hz.QuadPart));
    return 0;
}
