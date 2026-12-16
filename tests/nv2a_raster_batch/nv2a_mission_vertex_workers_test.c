/* Exercise the real vertex fetch, interpreter and shared eight-worker pool. */
#include "nv2a_pb_exec.c"

enum { POSITIONS = 0x60000, COLORS = 0x70000, UVS = 0x78000 };
static Nv2aVshOutput serial_output[NV_MAX_INDICES];

static void upload_mov(unsigned slot, unsigned input, unsigned output, int final)
{
    uint32_t instruction[4] = {0, (1u << 21) | (input << 9) | 0x1Bu, 2u << 26,
                               0xF800u | (output << 3) | (unsigned)final};
    nv2a_vsh_set_instruction(slot, instruction);
}

static void setup_vertices(void)
{
    uint8_t *memory = (uint8_t *)xbox_GetMemoryOffset();
    for (unsigned i = 0; i < NV_MAX_INDICES; ++i) {
        uint32_t packed = 0xAABB0000u + 131u * i;
        float base = ((int)i - 1024) / 2048.0f;
        float position[] = {base, 0.25f - base * 0.5f, base * base, 1.25f};
        float uv[] = {base + 1.0f, 2 * base, 0.0f, 0.75f};
        memcpy(memory + POSITIONS + i * sizeof position, position, sizeof position);
        memcpy(memory + COLORS + i * sizeof packed, &packed, sizeof packed);
        memcpy(memory + UVS + i * sizeof uv, uv, sizeof uv);
        s_gpu.idx[i] = (31u * i) % NV_MAX_INDICES;
    }
    s_gpu.attr[0] = (VertexAttr){.offset = POSITIONS, .size = 4, .stride = 16, .type = 2};
    s_gpu.attr[3] = (VertexAttr){.offset = COLORS, .size = 4, .stride = 4, .type = 0};
    s_gpu.attr[9] = (VertexAttr){.offset = UVS, .size = 4, .stride = 16, .type = 2};
    for (unsigned row = 0; row < 4; ++row) {
        const float matrix[4][4] = {
            {0.5f, 0.25f, 0.125f, 0.5f}, {0.125f, 1.0f, 0.5f, 0.5f},
            {0.25f, 0.25f, 1.0f, 0.125f}, {0.0f, 0.0f, 0.125f, 2.0f},
        };
        nv2a_vsh_set_constant(row, matrix[row]);
        uint32_t instruction[4] = {
            0, (7u << 21) | (row << 13) | 0x1Bu,
            (2u << 26) | (0x1Bu << 17) | (3u << 11),
            ((8u >> row) << 12) | (1u << 11),
        };
        nv2a_vsh_set_instruction(row, instruction);
    }
    upload_mov(4, 3, 3, 0);
    upload_mov(5, 9, 9, 1);
    nv2a_vsh_set_start_slot(0);
}

static int measure(uint32_t count)
{
    uint64_t serial = 0, threaded = 0;
    uint32_t mask = nv2a_vsh_input_mask();
    if (mask != ((1u << 0) | (1u << 3) | (1u << 9)))
        return 0;
    /* Even with writes enabled, this program writes only vertex output. */
    nv2a_vsh_set_cxt_write(1);
    for (unsigned retry = 0; retry < 42; ++retry) {
        uint64_t times[2];
        for (unsigned pass = 0; pass < 2; ++pass) {
            int want_parallel = (retry ^ pass) & 1u;
            int parallel = 0;
            uint64_t begin = raster_perf_now();
            int ok;
            /* The reference is the one-vertex scalar interpreter; the
             * selected path batches four vertices (nv2a_vsh_run4). */
            s_xf_batch4 = 0;
            ok = want_parallel ? transform_vertices(count, mask, &parallel)
                               : transform_vertices_serial(count, mask);
            if (!ok)
                return 0;
            times[want_parallel] = raster_perf_now() - begin;
            if (parallel != (want_parallel && count >= NV_VERTEX_MT_MIN_VERTICES))
                return 0;
            if (pass == 0)
                memcpy(serial_output, s_xf, count * sizeof(*s_xf));
            else if (memcmp(serial_output, s_xf, count * sizeof(*s_xf)))
                return 0;
        }
        if (retry >= 2) {
            serial += times[0];
            threaded += times[1];
        }
    }
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    double scale = 1000.0 / (40.0 * frequency.QuadPart);
    printf("%u vertices, exact output: serial %.3f ms, selected path %.3f ms\n",
           count, serial * scale, threaded * scale);
    return 1;
}

static int check_ordered_constant_write(void)
{
    uint32_t write[4] = {0, (1u << 21) | 0x1Bu, 2u << 26, (15u << 12) | (7u << 3)};
    uint32_t read[4] = {0, (1u << 21) | (7u << 13) | 0x1Bu, 3u << 26, 0xF801u};
    int parallel;
    nv2a_vsh_set_instruction(0, write);
    nv2a_vsh_set_instruction(1, read);
    nv2a_vsh_set_cxt_write(1);
    uint32_t mask = nv2a_vsh_input_mask();
    if (!transform_vertices(NV_MAX_INDICES, mask, &parallel) || parallel)
        return 0;
    float last[4];
    memcpy(last, (const uint8_t *)xbox_GetMemoryOffset() + POSITIONS
                 + s_gpu.idx[NV_MAX_INDICES - 1] * sizeof last, sizeof last);
    if (memcmp(last, nv2a_vsh_constant(7), sizeof last))
        return 0;
    nv2a_vsh_set_start_slot(NV2A_VSH_SLOTS);
    nv2a_vsh_set_cxt_write(0);
    return !transform_vertices(NV_MAX_INDICES, nv2a_vsh_input_mask(), &parallel) && !parallel;
}

static int check_row_pool_handoff(void)
{
    enum { TARGET = 0x10000, WIDTH = 256 };
    uint32_t *color = (uint32_t *)((uint8_t *)xbox_GetMemoryOffset() + TARGET);
    Nv2aVshOutput v[4] = {0};
    memset(color, 0x30, WIDTH * WIDTH * sizeof(*color));
    s_gpu.color_offset = TARGET;
    s_gpu.pitch = WIDTH * 4;
    s_gpu.clip_w = s_gpu.clip_h = WIDTH;
    s_gpu.color_mask = 0x01010101u;
    s_gpu.format = 8;
    for (unsigned i = 0; i < 4; ++i) {
        v[i].pos[0] = i & 1u ? WIDTH : 0;
        v[i].pos[1] = i & 2u ? WIDTH : 0;
        v[i].pos[3] = 1.0f;
        v[i].d0[0] = 0.25f;
        v[i].d0[1] = 0.5f;
        v[i].d0[2] = 0.75f;
        v[i].d0[3] = 1.0f;
    }
    raster_xf_triangle(&v[0], &v[1], &v[2]);
    raster_xf_triangle(&v[2], &v[1], &v[3]);
    xf_queue_flush();
    for (unsigned i = 0; i < WIDTH * WIDTH; ++i)
        if (color[i] != 0xFF4080BFu)
            return 0;
    return 1;
}

int main(void)
{
    _putenv("RECOMP_RASTER_THREADS=8");
    if (raster_pool_size() != 8)
        return 1;
    setup_vertices();
    if (!measure(1023) || !measure(1024) || !measure(2048) || !measure(4096)
        || !check_row_pool_handoff() || !measure(1024) || !check_ordered_constant_write())
        return 2;
    puts("Vertex/raster handoff, ordered constant writes and missing-program fallback passed");
    return 0;
}
