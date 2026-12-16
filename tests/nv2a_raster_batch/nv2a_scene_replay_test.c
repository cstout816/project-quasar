/* Replay a captured Mission 00 frame (RECOMP_SCENE_CAPTURE) draw by draw:
 * each draw runs once on the software rasteriser and once on the Vulkan
 * scene renderer, from the same starting colour and untouched depth, into a
 * scratch surface with the draw's own pitch and clip. Draws whose results
 * differ are listed with their state, worst first, and grouped by state.
 *
 * Usage: fixture.exe <capture> [out-dir]   (out-dir gets the worst draw's
 * CPU and GPU images as BMP). */
#include "nv2a_pb_exec.c"

void fixture_set_guest_memory(uint8_t *base, size_t mapped, size_t contiguous);

enum { LOW_BYTES = 64u << 20, CONTIG_BYTES = 64u << 20, ZETA = 0x00F00000u };
#define BASE_COLOR 0xFF404040u

typedef struct {
    const uint8_t *state[3];
    uint32_t state_len[3];
    uint32_t n, color_addr, seq, swap;
    const Nv2aVshOutput *verts;
} Draw;

typedef struct {
    uint32_t seq, bad, covered;
    double mean;
} Result;

static uint8_t *s_guest;
static uint32_t s_scratch;
static uint32_t *s_ref;

static int read_file(const char *path, uint8_t **data, size_t *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *data = malloc((size_t)n);
    *size = (size_t)n;
    if (!*data || fread(*data, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return 0;
    }
    fclose(f);
    return 1;
}

static int guest_range(uint32_t at, uint32_t n)
{
    uint64_t end = (uint64_t)at + n;
    return end <= LOW_BYTES || (at >= XBOX_CONTIG_BASE && end <= (uint64_t)XBOX_CONTIG_BASE + CONTIG_BYTES);
}

static void restore(const Draw *d)
{
    uint8_t *base = (uint8_t *)&s_gpu;
    size_t a = (size_t)((uint8_t *)s_gpu.idx - base);
    size_t b = a + sizeof(s_gpu.idx);
    size_t c = (size_t)((uint8_t *)s_gpu.inline_buf - base);
    size_t e = c + sizeof(s_gpu.inline_buf);
    memcpy(base, d->state[0], a);
    memcpy(base + b, d->state[1], c - b);
    memcpy(base + e, d->state[2], sizeof(s_gpu) - e);
    memcpy(s_xf, d->verts, (size_t)d->n * sizeof(Nv2aVshOutput));
    s_gpu.color_offset = s_scratch;
    s_gpu.zeta_offset = ZETA;
    s_xf_unique = 0;
}

static uint32_t target_rows(void)
{
    uint32_t rows = s_gpu.clip_y + s_gpu.clip_h;
    return rows > 1024 ? 1024 : rows;
}

static void reset_target(void)
{
    uint32_t rows = target_rows(), words = s_gpu.pitch / 4;
    uint32_t *p = (uint32_t *)(s_guest + s_scratch);
    float *z = zbuf_for(ZETA, 1);
    for (size_t i = 0; i < (size_t)rows * words; ++i)
        p[i] = BASE_COLOR;
    for (size_t i = 0; i < (size_t)NV_ZBUF_W * NV_ZBUF_H; ++i)
        z[i] = NV2A_SCENE_ZFAR_RAW;
}

static void cpu_raster(uint32_t n)
{
    uint32_t i;
    switch (s_gpu.prim) {
    case NV_PRIM_LINES:
        for (i = 0; i + 1 < n; i += 2) raster_xf_line(&s_xf[i], &s_xf[i + 1]);
        break;
    case NV_PRIM_LINE_LOOP:
    case NV_PRIM_LINE_STRIP:
        for (i = 0; i + 1 < n; ++i) raster_xf_line(&s_xf[i], &s_xf[i + 1]);
        if (s_gpu.prim == NV_PRIM_LINE_LOOP && n > 2) raster_xf_line(&s_xf[n - 1], &s_xf[0]);
        break;
    case NV_PRIM_TRIANGLES:
        for (i = 0; i + 2 < n; i += 3) raster_xf_clipped(&s_xf[i], &s_xf[i + 1], &s_xf[i + 2]);
        break;
    case NV_PRIM_TRIANGLE_STRIP:
        for (i = 0; i + 2 < n; i++) raster_xf_clipped(&s_xf[i], &s_xf[i + 1], &s_xf[i + 2]);
        break;
    case NV_PRIM_TRIANGLE_FAN:
    case NV_PRIM_POLYGON:
        for (i = 1; i + 1 < n; i++) raster_xf_clipped(&s_xf[0], &s_xf[i], &s_xf[i + 1]);
        break;
    case NV_PRIM_QUADS:
        for (i = 0; i + 3 < n; i += 4) {
            raster_xf_clipped(&s_xf[i], &s_xf[i + 1], &s_xf[i + 2]);
            raster_xf_clipped(&s_xf[i], &s_xf[i + 2], &s_xf[i + 3]);
        }
        break;
    case NV_PRIM_QUAD_STRIP:
        for (i = 0; i + 3 < n; i += 2) {
            raster_xf_clipped(&s_xf[i], &s_xf[i + 1], &s_xf[i + 3]);
            raster_xf_clipped(&s_xf[i], &s_xf[i + 3], &s_xf[i + 2]);
        }
        break;
    default:
        break;
    }
    xf_queue_flush();
}

static void describe(const Draw *d, char *out, size_t size)
{
    int k = 0;
    restore(d);
    k += snprintf(out + k, size - k,
                  "prog=%05X ctl=%08X f0=%08X f1=%08X fog=%u/%04X blend=%u %04X/%04X/%04X "
                  "depth=%u/%03X/%u at=%u/%03X/%02X mask=%08X prim=%u n=%u target=%ux%u",
                  s_gpu.rc.stage_program, s_gpu.rc.control, s_gpu.rc.final0, s_gpu.rc.final1,
                  s_gpu.fog_enable, s_gpu.fog_mode, s_gpu.blend_enable, s_gpu.blend_sfactor,
                  s_gpu.blend_dfactor, s_gpu.blend_equation, s_gpu.depth_test, s_gpu.depth_func,
                  s_gpu.depth_mask, s_gpu.alpha_test, s_gpu.alpha_func, s_gpu.alpha_ref,
                  s_gpu.color_mask, s_gpu.prim, d->n, s_gpu.pitch / 4, target_rows());
    for (int st = 0; st < 4; ++st)
        if (s_gpu.texs[st].valid)
            k += snprintf(out + k, size - k, " t%d=%02X:%ux%u:f%08X:a%u%u@%08X", st, s_gpu.texs[st].color,
                          s_gpu.texs[st].width, s_gpu.texs[st].height, s_gpu.texs[st].filter,
                          s_gpu.texs[st].addr_u, s_gpu.texs[st].addr_v, s_gpu.texs[st].offset);
    for (int i = 0; i < 2; ++i)
        k += snprintf(out + k, size - k, " s%d=%08X/%08X/%08X/%08X", i, s_gpu.rc.color_icw[i],
                      s_gpu.rc.alpha_icw[i], s_gpu.rc.color_ocw[i], s_gpu.rc.alpha_ocw[i]);
}

static void write_bmp(const char *path, const uint32_t *px, uint32_t w, uint32_t h, uint32_t stride)
{
    FILE *f = fopen(path, "wb");
    uint32_t row = w * 3, pad = (4 - row % 4) % 4, size = 54 + (row + pad) * h;
    uint8_t head[54] = {'B', 'M'};
    if (!f)
        return;
    memcpy(head + 2, &size, 4);
    head[10] = 54; head[14] = 40;
    memcpy(head + 18, &w, 4);
    memcpy(head + 22, &h, 4);
    head[26] = 1; head[28] = 24;
    fwrite(head, 1, 54, f);
    for (uint32_t y = h; y-- > 0;) {
        for (uint32_t x = 0; x < w; ++x)
            fwrite(&px[(size_t)y * stride + x], 1, 3, f);
        fwrite("\0\0\0", 1, pad, f);
    }
    fclose(f);
}

static int compare_draw(const Draw *d, Result *r, const char *dump_dir)
{
    uint32_t rows, words, *target = (uint32_t *)(s_guest + 0);
    double sum = 0.0;

    restore(d);
    rows = target_rows();
    words = s_gpu.pitch / 4;
    target = (uint32_t *)(s_guest + s_scratch);
    if (!words || !rows || s_gpu.pitch % 4 || (size_t)rows * s_gpu.pitch > 8u << 20)
        return 0;
    nv2a_set_scene_backend(NULL);
    reset_target();
    cpu_raster(d->n);
    memcpy(s_ref, target, (size_t)rows * s_gpu.pitch);

    restore(d);
    /* Diagnostic knobs, GPU half only: REPLAY_GPU_NO_DEPTH, REPLAY_GPU_NO_FOG,
     * REPLAY_GPU_ONE_STAGE (combiner stage count forced to 1). */
    if (getenv("REPLAY_GPU_NO_DEPTH"))
        s_gpu.depth_test = s_gpu.depth_mask = 0;
    if (getenv("REPLAY_GPU_NO_ZPASS"))
        s_gpu.zpass_enable = 0;
    if (getenv("REPLAY_GPU_NO_FOG"))
        s_gpu.fog_enable = 0;
    if (getenv("REPLAY_GPU_ONE_STAGE"))
        s_gpu.rc.control = (s_gpu.rc.control & ~0xFFu) | 1u;
    if (getenv("REPLAY_GPU_W1") || getenv("REPLAY_GPU_Z0"))
        for (uint32_t k = 0; k < d->n; ++k) {
            if (getenv("REPLAY_GPU_W1")) s_xf[k].pos[3] = 1.0f;
            if (getenv("REPLAY_GPU_Z0")) s_xf[k].pos[2] = 0.0f;
        }
    if (getenv("REPLAY_GPU_FMT8"))
        s_gpu.format = (s_gpu.format & ~0xFu) | 8u;
    if (getenv("REPLAY_GPU_NO_RC"))
        s_gpu.rc_seen = 0;
    if (getenv("REPLAY_GPU_DROP_TEX")) {               /* bit mask of stages */
        uint32_t m = (uint32_t)strtoul(getenv("REPLAY_GPU_DROP_TEX"), NULL, 0);
        for (int st = 0; st < 4; ++st)
            if (m & (1u << st))
                s_gpu.texs[st].valid = 0;
    }
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    reset_target();
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    s_scene_cpu_refused = s_scene_cpu_zpass = 0;
    if (!scene_program_draw(d->n) || s_scene_cpu_refused || s_scene_cpu_zpass)
        return 0;
    scene_zpass_collect();
    scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_READ_DEPTH
               | NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    r->seq = d->seq;
    r->bad = r->covered = 0;
    for (uint32_t y = s_gpu.clip_y; y < rows; ++y)
        for (uint32_t x = s_gpu.clip_x; x < s_gpu.clip_x + s_gpu.clip_w && x < words; ++x) {
            uint32_t a = s_ref[(size_t)y * words + x], b = target[(size_t)y * words + x], m = 0;
            if (a != BASE_COLOR || b != BASE_COLOR)
                r->covered++;
            for (int c = 0; c < 24; c += 8) {
                int v = (int)((a >> c) & 255) - (int)((b >> c) & 255);
                uint32_t av = (uint32_t)(v < 0 ? -v : v);
                if (av > m) m = av;
                sum += av;
            }
            r->bad += m > 24;
        }
    r->mean = r->covered ? sum / (r->covered * 3.0) : 0.0;
    if (dump_dir) {
        char path[1024];
        snprintf(path, sizeof path, "%s/draw-%04u-cpu.bmp", dump_dir, d->seq);
        write_bmp(path, s_ref, words < 1024 ? words : 1024, rows, words);
        snprintf(path, sizeof path, "%s/draw-%04u-gpu.bmp", dump_dir, d->seq);
        write_bmp(path, target, words < 1024 ? words : 1024, rows, words);
    }
    return 1;
}

static int by_bad(const void *a, const void *b)
{
    const Result *x = a, *y = b;
    return x->bad < y->bad ? 1 : x->bad > y->bad ? -1 : 0;
}

/* --selftest <file>: write a two-draw capture through the runtime's own
 * capture code (textured blend and fogged DXT1, as in the scene fixture). */
static int write_selftest(const char *path)
{
    static uint8_t mem[0x400000];
    uint32_t seed = 7;
    fixture_set_guest_memory(mem, sizeof mem, 0);
    for (size_t i = 0; i < sizeof mem; i += 4) {
        seed = seed * 1664525u + 1013904223u;
        memcpy(mem + i, &seed, 4);
    }
    s_cap_file = fopen(path, "wb");
    if (!s_cap_file)
        return 0;
    s_cap_state = 1;
    scene_cap_u32(0x50414353u);
    scene_cap_u32(3);
    scene_cap_u32((uint32_t)sizeof(s_gpu));
    scene_cap_u32((uint32_t)sizeof(Nv2aVshOutput));
    scene_cap_u32(0);
    for (int c = 0; c < 2; ++c) {
        memset(&s_gpu.rc, 0, sizeof(s_gpu.rc));
        memset(s_gpu.texs, 0, sizeof(s_gpu.texs));
        s_gpu.rc_seen = 1; s_gpu.format = 0x08; s_gpu.color_offset = 0x100000; s_gpu.pitch = 256 * 4;
        s_gpu.clip_x = s_gpu.clip_y = 0; s_gpu.clip_w = s_gpu.clip_h = 256;
        s_gpu.color_mask = 0x01010101u; s_gpu.depth_func = 0x203; s_gpu.prim = NV_PRIM_TRIANGLES;
        s_gpu.rc.control = 0x00011101u; s_gpu.rc.stage_program = 1;
        s_gpu.rc.color_icw[0] = 0xC4C80000u; s_gpu.rc.alpha_icw[0] = 0xD4D81010u;
        s_gpu.rc.color_ocw[0] = s_gpu.rc.alpha_ocw[0] = 0xC0u;
        s_gpu.rc.final0 = 0x200C0000u; s_gpu.rc.final1 = 0x00001C80u;
        s_gpu.texs[0] = (Texture){ .valid = 1, .color = c ? 0x0C : 0x06, .width = 64, .height = 64,
                                   .offset = 0x200000, .addr_u = 1, .addr_v = 1, .filter = 0x01012000u };
        s_gpu.fog_enable = c;
        s_gpu.fog_mode = 0x2601; s_gpu.fog_param[0] = 1.2f; s_gpu.fog_param[1] = -0.9f;
        for (int i = 0; i < 6; ++i) {
            float x = (i == 1 || i == 4 || i == 5) ? 256.0f : 0.0f;
            float y = (i == 2 || i == 3 || i == 5) ? 256.0f : 0.0f;
            memset(&s_xf[i], 0, sizeof(s_xf[i]));
            s_xf[i].pos[0] = x; s_xf[i].pos[1] = y; s_xf[i].pos[3] = 1.0f;
            s_xf[i].tex[0][0] = x / 256.0f; s_xf[i].tex[0][1] = y / 256.0f; s_xf[i].tex[0][3] = 1.0f;
            s_xf[i].d0[0] = 0.9f; s_xf[i].d0[1] = 0.7f; s_xf[i].d0[2] = 0.5f; s_xf[i].d0[3] = 1.0f;
            s_xf[i].fog[0] = x / 256.0f;
        }
        scene_capture_draw(6, s_xf, NULL, 0);
    }
    /* The fogged quad again through the unique-vertex form: four vertices
     * and a remap, as vertex reuse leaves them. */
    {
        static const uint16_t remap[6] = { 0, 1, 2, 2, 1, 3 };
        static const int corner[4] = { 0, 1, 2, 5 };
        for (int i = 0; i < 4; ++i)
            s_reuse_out[i] = s_xf[corner[i]];
        memcpy(s_reuse_remap, remap, sizeof remap);
        scene_capture_clear(0xF0);
        scene_capture_report(0x01000000u, 1234);
        scene_capture_draw(6, s_reuse_out, s_reuse_remap, 4);
    }
    fclose(s_cap_file);
    s_cap_file = NULL;
    s_cap_state = 2;
    printf("selftest capture: %u draws, %u texture ranges, %zu bytes\n", s_cap_draws, s_cap_texs, s_cap_bytes);
    return 1;
}

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "--selftest")) {
        if (!write_selftest(argv[2]))
            return 2;
        argv[1] = argv[2];
        argc = 2;
    }
    {
    uint8_t *file, *p, *end;
    size_t size;
    uint32_t contig, ndraws = 0, ntex = 0, skipped = 0, refused = 0, unique;
    uint32_t nswaps = 0, nskips = 0, nclears = 0, nreports = 0;
    Draw *draws;
    Result *results;
    HWND window;

    if (argc < 2 || !read_file(argv[1], &file, &size)) {
        fprintf(stderr, "usage: fixture <capture> [out-dir]\n");
        return 2;
    }
    p = file;
    end = file + size;
    if (size < 20 || ((uint32_t *)p)[0] != 0x50414353u || ((uint32_t *)p)[1] != 3
        || ((uint32_t *)p)[2] != sizeof(s_gpu) || ((uint32_t *)p)[3] != sizeof(Nv2aVshOutput)) {
        fprintf(stderr, "capture header does not match this build (s_gpu %zu, vertex %zu)\n",
                sizeof(s_gpu), sizeof(Nv2aVshOutput));
        return 2;
    }
    contig = ((uint32_t *)p)[4];
    p += 20;
    s_guest = VirtualAlloc(NULL, (size_t)XBOX_CONTIG_BASE + CONTIG_BYTES, MEM_RESERVE, PAGE_NOACCESS);
    if (!s_guest || !VirtualAlloc(s_guest, LOW_BYTES, MEM_COMMIT, PAGE_READWRITE)
        || !VirtualAlloc(s_guest + XBOX_CONTIG_BASE, CONTIG_BYTES, MEM_COMMIT, PAGE_READWRITE))
        return 2;
    fixture_set_guest_memory(s_guest, LOW_BYTES, CONTIG_BYTES);
    (void)contig;
    /* The scratch surface sits in the contiguous window above every texture. */
    s_scratch = XBOX_CONTIG_BASE + CONTIG_BYTES - (8u << 20);
    s_ref = malloc(8u << 20);
    draws = calloc(8192, sizeof(Draw));
    results = calloc(8192, sizeof(Result));
    while (p + 8 <= end && ndraws < 8192) {
        uint32_t tag = ((uint32_t *)p)[0];
        p += 4;
        if (tag == 0x54584554u) {                       /* TEXT */
            uint32_t at = ((uint32_t *)p)[0], n = ((uint32_t *)p)[1];
            p += 8;
            if (guest_range(at, n) && !(at < s_scratch + (8u << 20) && at + n > s_scratch))
                memcpy(s_guest + at, p, n);
            else
                skipped++;
            p += n;
            ntex++;
        } else if (tag == 0x57415244u) {                /* DRAW */
            Draw *d = &draws[ndraws++];
            d->seq = ((uint32_t *)p)[0];
            d->color_addr = ((uint32_t *)p)[1];
            p += 8;
            for (int i = 0; i < 3; ++i) {
                d->state_len[i] = *(uint32_t *)p;
                p += 4;
                d->state[i] = p;
                p += d->state_len[i];
            }
            d->n = ((uint32_t *)p)[0];
            unique = ((uint32_t *)p)[1];
            p += 8;
            if (unique) {
                /* Unique vertices plus a 16-bit remap: expand per index. */
                const Nv2aVshOutput *u = (const Nv2aVshOutput *)p;
                const uint16_t *remap = (const uint16_t *)(p + (size_t)unique * sizeof(Nv2aVshOutput));
                Nv2aVshOutput *x = malloc((size_t)d->n * sizeof(Nv2aVshOutput));
                for (uint32_t k = 0; k < d->n; ++k)
                    x[k] = u[remap[k]];
                d->verts = x;
                p += (size_t)unique * sizeof(Nv2aVshOutput) + (size_t)d->n * 2;
            } else {
                d->verts = (const Nv2aVshOutput *)p;
                p += (size_t)d->n * sizeof(Nv2aVshOutput);
            }
            d->swap = nswaps;
        } else if (tag == 0x50494B53u) {                /* SKIP */
            printf("skip n=%u in swap %u\n", *(uint32_t *)p, nswaps);
            nskips++;
            p += 4;
        } else if (tag == 0x53524C43u) {                /* CLRS */
            uint32_t param = ((uint32_t *)p)[0], color = ((uint32_t *)p)[1];
            p += 8;
            for (int i = 0; i < 3; ++i)
                p += 4 + *(uint32_t *)p;
            if (getenv("REPLAY_LIST"))
                printf("clear %X color=%08X before draw %u\n", param, color, ndraws);
            nclears++;
        } else if (tag == 0x54504552u) {                /* REPT */
            if (getenv("REPLAY_LIST"))
                printf("report %08X count=%u before draw %u\n", ((uint32_t *)p)[0], ((uint32_t *)p)[1], ndraws);
            nreports++;
            p += 8;
        } else if (tag == 0x50415753u) {                /* SWAP */
            printf("swap %u: %u scene draws, %u executor draws, %u triangles\n",
                   nswaps, ((uint32_t *)p)[0], ((uint32_t *)p)[1], ((uint32_t *)p)[2]);
            nswaps++;
            p += 12;
        } else {
            fprintf(stderr, "bad record tag %08X at %zu\n", tag, (size_t)(p - 4 - file));
            return 2;
        }
    }
    printf("capture: %u draws, %u texture ranges (%u outside the replay window), "
           "%u swaps, %u skipped draws, %u clears, %u reports\n",
           ndraws, ntex, skipped, nswaps, nskips, nclears, nreports);
    if (getenv("REPLAY_VERTS")) {
        uint32_t want = (uint32_t)atoi(getenv("REPLAY_VERTS"));
        for (uint32_t i = 0; i < ndraws; ++i) {
            if (draws[i].seq != want)
                continue;
            restore(&draws[i]);
            printf("draw %u: clip %u,%u %ux%u zscale %g surface_format %08X zeta format bits %08X\n",
                   want, s_gpu.clip_x, s_gpu.clip_y, s_gpu.clip_w, s_gpu.clip_h,
                   (double)NV2A_SCENE_ZSCALE, s_gpu.format, s_gpu.format >> 4);
            printf("  fog_color %08X final0 %08X final1 %08X c0 %08X c1 %08X\n", s_gpu.fog_color,
                   s_gpu.rc.final0, s_gpu.rc.final1, s_gpu.rc.final_c0, s_gpu.rc.final_c1);
            for (int st = 0; st < 2; ++st)
                printf("  stage %d icw %08X/%08X ocw %08X/%08X f0 %08X f1 %08X\n", st,
                       s_gpu.rc.color_icw[st], s_gpu.rc.alpha_icw[st], s_gpu.rc.color_ocw[st],
                       s_gpu.rc.alpha_ocw[st], s_gpu.rc.factor0[st], s_gpu.rc.factor1[st]);
            for (int st = 0; st < 4; ++st)
                printf("  tex %d valid %u fmt %02X %ux%u pitch %u offset %08X\n", st, s_gpu.texs[st].valid,
                       s_gpu.texs[st].color, s_gpu.texs[st].width, s_gpu.texs[st].height,
                       s_gpu.texs[st].pitch, s_gpu.texs[st].offset);
            for (uint32_t k = 0; k < draws[i].n && k < 8; ++k) {
                const Nv2aVshOutput *v = &draws[i].verts[k];
                printf("  v%u pos %g %g %g %g fog %g tex0 %g %g %g %g d0 %g %g %g %g d1 %g %g %g %g\n", k,
                       v->pos[0], v->pos[1], v->pos[2], v->pos[3], v->fog[0], v->tex[0][0], v->tex[0][1],
                       v->tex[0][2], v->tex[0][3], v->d0[0], v->d0[1], v->d0[2], v->d0[3],
                       v->d1[0], v->d1[1], v->d1[2], v->d1[3]);
            }
        }
    }
    if (getenv("REPLAY_LIST")) {
        for (uint32_t i = 0; i < ndraws; ++i) {
            char line[1024];
            describe(&draws[i], line, sizeof line);
            printf("list %4u swap=%u color=%08X  %s\n", draws[i].seq, draws[i].swap,
                   draws[i].color_addr, line);
        }
    }

    /* REPLAY_FRAME=<swap> with an out-dir: draw that swap's draws in order on
     * the software rasteriser into their own targets and write each 640x480
     * target as frame-<swap>-<address>.bmp. */
    if (getenv("REPLAY_FRAME") && argc > 2) {
        uint32_t want = (uint32_t)atoi(getenv("REPLAY_FRAME")), targets[16], nt = 0;
        nv2a_set_scene_backend(NULL);
        for (uint32_t i = 0; i < ndraws; ++i) {
            const Draw *d = &draws[i];
            uint32_t t;
            if (d->swap != want)
                continue;
            restore(d);
            s_gpu.color_offset = d->color_addr;
            for (t = 0; t < nt && targets[t] != d->color_addr; ++t)
                ;
            if (t == nt && nt < 16) {
                uint32_t *p = (uint32_t *)(s_guest + d->color_addr);
                targets[nt++] = d->color_addr;
                for (size_t k = 0; k < (size_t)480 * (s_gpu.pitch / 4); ++k)
                    p[k] = BASE_COLOR;
                float *z = zbuf_for(ZETA, 1);
                for (size_t k = 0; k < (size_t)NV_ZBUF_W * NV_ZBUF_H; ++k)
                    z[k] = NV2A_SCENE_ZFAR_RAW;
            }
            cpu_raster(d->n);
        }
        for (uint32_t t = 0; t < nt; ++t) {
            char path[1024];
            snprintf(path, sizeof path, "%s/frame-%u-%08X.bmp", argv[2], want, targets[t]);
            write_bmp(path, (const uint32_t *)(s_guest + targets[t]), 640, 480, 640);
            printf("wrote %s\n", path);
        }
        return 0;
    }

    _putenv("RECOMP_RASTER_THREADS=8");
    window = CreateWindowExA(0, "STATIC", "scene replay", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480,
                             NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!window || !xbox_vulkan_presenter_start(window, 640, 480))
        return 2;

    {
        uint32_t nres = 0, worst = 0;
        uint64_t bad_total = 0, covered_total = 0;
        for (uint32_t i = 0; i < ndraws; ++i) {
            Result r;
            if (getenv("REPLAY_ONLY") && draws[i].seq != (uint32_t)atoi(getenv("REPLAY_ONLY")))
                continue;
            if (!compare_draw(&draws[i], &r, NULL)) {
                refused++;
                continue;
            }
            results[nres++] = r;
            bad_total += r.bad;
            covered_total += r.covered;
        }
        qsort(results, nres, sizeof(Result), by_bad);
        printf("compared %u draws (%u refused or skipped): %llu of %llu covered pixels differ by more than 24\n",
               nres, refused, (unsigned long long)bad_total, (unsigned long long)covered_total);
        for (uint32_t i = 0; i < nres && i < 30 && results[i].bad; ++i) {
            char line[1024];
            describe(&draws[results[i].seq], line, sizeof line);
            printf("draw %4u bad %6u of %6u mean %.1f  %s\n", results[i].seq, results[i].bad,
                   results[i].covered, results[i].mean, line);
            if (i == 0)
                worst = results[i].seq;
        }
        if (argc > 2 && getenv("REPLAY_DUMP")) {
            uint32_t want = (uint32_t)atoi(getenv("REPLAY_DUMP"));
            for (uint32_t i = 0; i < ndraws; ++i)
                if (draws[i].seq == want) {
                    Result r;
                    compare_draw(&draws[i], &r, argv[2]);
                    printf("draw %u images written to %s\n", want, argv[2]);
                }
        } else if (argc > 2 && nres && results[0].bad) {
            Result r;
            compare_draw(&draws[worst], &r, argv[2]);
            printf("worst draw images written to %s\n", argv[2]);
        }
    }
    nv2a_set_scene_backend(NULL);
    xbox_vulkan_presenter_stop();
    DestroyWindow(window);
    return 0;
    }
}
