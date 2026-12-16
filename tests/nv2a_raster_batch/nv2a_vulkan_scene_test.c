/* The Vulkan scene renderer against the software rasteriser.
 *
 * Each case draws the same transformed vertices twice, once through the CPU
 * path (raster_xf_clipped) and once through scene_program_draw() on the
 * Vulkan backend, from the same starting colour and depth, then compares the
 * colour surface and the depth buffer. The GPU rasterises with different
 * edge rules and fixed-point texture filtering, so a case passes when nearly
 * every pixel matches within a few levels. */
#include "nv2a_pb_exec.c"

enum { W = 256, H = 256, COLOR = 0x100000, RT = 0x140000, TEX = 0x180000,
       DXT = 0x1A0000, ZETA = 0x1C0000 };
static uint32_t reference[W * H];
static float reference_z[NV_ZBUF_W * H];
static float s_zinit = 16777215.0f;

static uint32_t *surface(uint32_t at)
{
    return (uint32_t *)((uint8_t *)xbox_GetMemoryOffset() + at);
}

static void fill_noise(uint32_t at, size_t bytes, uint32_t seed)
{
    uint8_t *p = (uint8_t *)xbox_GetMemoryOffset() + at;
    for (size_t i = 0; i < bytes; i += 4) {
        seed = seed * 1664525u + 1013904223u;
        memcpy(p + i, &seed, 4);
    }
}

static void base_state(uint32_t color)
{
    memset(&s_gpu.rc, 0, sizeof(s_gpu.rc));
    memset(s_gpu.texs, 0, sizeof(s_gpu.texs));
    s_gpu.rc_seen = 1;
    s_gpu.format = 0x08;
    s_gpu.color_offset = color;
    s_gpu.pitch = W * 4;
    s_gpu.clip_x = s_gpu.clip_y = 0;
    s_gpu.clip_w = W;
    s_gpu.clip_h = H;
    s_gpu.zeta_offset = ZETA;
    s_gpu.color_mask = 0x01010101u;
    s_gpu.blend_enable = 0;
    s_gpu.depth_test = s_gpu.depth_mask = 0;
    s_gpu.depth_func = 0x203;
    s_gpu.alpha_test = 0;
    s_gpu.fog_enable = 0;
    s_gpu.zpass_enable = 0;
    s_gpu.prim = NV_PRIM_TRIANGLES;
    /* diffuse * texture 0 */
    s_gpu.rc.control = 0x00011101u;
    s_gpu.rc.stage_program = 1;
    s_gpu.rc.color_icw[0] = 0xC4C80000u;
    s_gpu.rc.alpha_icw[0] = 0xD4D81010u;
    s_gpu.rc.color_ocw[0] = s_gpu.rc.alpha_ocw[0] = 0xC0u;
    s_gpu.rc.final0 = 0x200C0000u;
    s_gpu.rc.final1 = 0x00001C80u;
}

static void vertex(uint32_t i, float x, float y, float z, float w,
                   float u, float v, float r, float g, float b, float a)
{
    Nv2aVshOutput *o = &s_xf[i];
    memset(o, 0, sizeof(*o));
    o->pos[0] = x; o->pos[1] = y; o->pos[2] = z; o->pos[3] = w;
    o->tex[0][0] = u; o->tex[0][1] = v; o->tex[0][3] = 1.0f;
    o->tex[1][0] = u; o->tex[1][1] = v; o->tex[1][3] = 1.0f;
    o->d0[0] = r; o->d0[1] = g; o->d0[2] = b; o->d0[3] = a;
    o->d1[0] = 0.1f; o->d1[1] = 0.05f; o->d1[2] = 0.0f; o->d1[3] = 0.0f;
    o->fog[0] = x / (float)W;
}

static void cpu_draw(uint32_t n)
{
    for (uint32_t i = 0; i + 2 < n; i += 3)
        raster_xf_clipped(&s_xf[i], &s_xf[i + 1], &s_xf[i + 2]);
    xf_queue_flush();
}

typedef void (*CaseSetup)(void);

/* Draw a case on the CPU and on the GPU from the same start; compare. */
static int run_case(const char *name, CaseSetup setup, uint32_t n, uint32_t color, int depth)
{
    uint32_t *target = surface(color);
    float *z;
    unsigned bad = 0, zbad = 0, maxd = 0;
    double sum = 0.0;

    nv2a_set_scene_backend(NULL);
    setup();
    fill_noise(color, W * H * 4, 99);
    z = zbuf_for(ZETA, 1);
    for (size_t i = 0; i < (size_t)NV_ZBUF_W * NV_ZBUF_H; ++i)
        z[i] = s_zinit;
    cpu_draw(n);
    memcpy(reference, target, sizeof(reference));
    memcpy(reference_z, z, sizeof(reference_z));

    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    s_scene_used = 0;
    setup();
    fill_noise(color, W * H * 4, 99);
    for (size_t i = 0; i < (size_t)NV_ZBUF_W * NV_ZBUF_H; ++i)
        z[i] = s_zinit;
    /* The GPU copies must not survive from the previous case. */
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    s_xf_unique = 0;
    if (!scene_program_draw(n) || s_scene_cpu_refused) {
        fprintf(stderr, "%s: GPU path refused the draw\n", name);
        return 0;
    }
    scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_READ_DEPTH
               | NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    for (unsigned p = 0; p < W * H; ++p) {
        uint32_t a = reference[p], b = target[p], d = 0;
        for (int c = 0; c < 32; c += 8) {
            int x = (int)((a >> c) & 255) - (int)((b >> c) & 255);
            uint32_t ad = (uint32_t)(x < 0 ? -x : x);
            if (ad > d) d = ad;
            sum += ad;
        }
        if (d > maxd) maxd = d;
        if (d > 3 && bad++ < 4)
            fprintf(stderr, "  %s pixel %u,%u CPU %08x GPU %08x\n", name, p % W, p / W, a, b);
        if (depth) {
            float zr = reference_z[(p / W) * NV_ZBUF_W + p % W];
            float zg = z[(p / W) * NV_ZBUF_W + p % W];
            if (fabsf(zr - zg) > 2.0f + fabsf(zr) * 1e-5f && zbad++ < 4)
                fprintf(stderr, "  %s depth %u,%u CPU %.1f GPU %.1f\n", name, p % W, p / W, zr, zg);
        }
    }
    printf("%-28s differing pixels %5u (%.2f%%), max %3u, mean %.3f, depth differing %u\n",
           name, bad, 100.0 * bad / (W * H), maxd, sum / (W * H * 4.0), zbad);
    return bad <= W * H / 100 && zbad <= W * H / 100 && sum / (W * H * 4.0) < 1.0;
}

static void case_textured_blend(void)
{
    base_state(COLOR);
    s_gpu.blend_enable = 1;
    s_gpu.blend_sfactor = 0x302;
    s_gpu.blend_dfactor = 0x303;
    s_gpu.blend_equation = 0x8006;
    s_gpu.texs[0] = (Texture){ .valid = 1, .color = 0x06, .width = 128, .height = 128,
                               .offset = TEX, .addr_u = 1, .addr_v = 1, .filter = 0x02062000u };
    vertex(0, 0, 0, 0, 1, -0.3f, -0.2f, 0.9f, 0.8f, 0.7f, 0.75f);
    vertex(1, W, 0, 0, 1, 1.7f, -0.2f, 0.5f, 0.9f, 0.6f, 0.6f);
    vertex(2, 0, H, 0, 1, -0.3f, 1.4f, 0.8f, 0.4f, 0.9f, 0.9f);
    s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
    vertex(5, W, H, 0, 1, 1.7f, 1.4f, 0.3f, 0.7f, 0.95f, 0.5f);
}

/* Two interpenetrating perspective triangles, depth LESS with writes. */
static void case_depth_perspective(void)
{
    base_state(COLOR);
    s_gpu.rc.stage_program = 0;
    s_gpu.rc.color_icw[0] = 0xC4200000u;          /* v0 * 1 */
    s_gpu.rc.alpha_icw[0] = 0xD4301000u;
    s_gpu.depth_test = s_gpu.depth_mask = 1;
    s_gpu.depth_func = 0x201;
    vertex(0, 10, 20, 1000000.0f, 1.0f, 0, 0, 1, 0, 0, 1);
    vertex(1, 240, 40, 9000000.0f, 4.0f, 0, 0, 1, 1, 0, 1);
    vertex(2, 60, 230, 5000000.0f, 2.0f, 0, 0, 1, 0, 1, 1);
    vertex(3, 230, 210, 500000.0f, 1.5f, 0, 0, 0, 1, 1, 1);
    vertex(4, 20, 120, 12000000.0f, 3.0f, 0, 0, 0, 0, 1, 1);
    vertex(5, 200, 10, 7000000.0f, 2.5f, 0, 0, 1, 1, 1, 1);
}

/* Untouched depth is far beyond the guest range: a draw at the far plane
 * with LESS must still pass, as it does in the software rasteriser. */
static void case_far_plane_fresh_depth(void)
{
    case_depth_perspective();
    for (uint32_t i = 0; i < 6; ++i)
        s_xf[i].pos[2] = 16777215.0f * (i & 1 ? 1.0f : 1.2f);
}

/* A triangle reaching behind the eye: near-plane clipping in both paths. */
static void case_near_clip(void)
{
    const float k[4] = {128.0f, -128.0f, 8388607.0f, 0.0f}, o[4] = {128.0f, 128.0f, 0.0f, 0.0f};
    const float clip[3][4] = {{-0.6f, -0.5f, 0.2f, 1.0f}, {0.8f, -0.4f, 0.9f, 2.0f},
                              {0.1f, 0.9f, -0.5f, -0.5f}};
    nv2a_vsh_set_constant(58, k);
    nv2a_vsh_set_constant(59, o);
    case_textured_blend();
    s_gpu.blend_enable = 0;
    for (int i = 0; i < 3; ++i) {
        float w = clip[i][3];
        vertex((uint32_t)i, clip[i][0] / w * k[0] + o[0], clip[i][1] / w * k[1] + o[1],
               clip[i][2] / w * k[2] + o[2], w, 0.1f + i * 0.4f, 0.2f + i * 0.3f,
               0.9f, 0.8f, 0.7f, 1.0f);
    }
}

/* DXT1 texture through the two-stage fog program, alpha-tested. */
static void case_dxt_fog(void)
{
    base_state(COLOR);
    s_gpu.texs[0] = (Texture){ .valid = 1, .color = 0x0C, .width = 64, .height = 64,
                               .offset = DXT, .addr_u = 0, .addr_v = 0, .filter = 0x01012000u };
    s_gpu.rc.control = 0x00011102u;
    s_gpu.rc.stage_program = 0x00001u;
    s_gpu.rc.final0 = 0x130C0305u;
    s_gpu.rc.final1 = 0x00001C80u;
    s_gpu.rc.color_icw[0] = 0xC420C120u;
    s_gpu.rc.alpha_icw[0] = 0xD430D130u;
    s_gpu.rc.color_ocw[0] = 0x00000D00u;
    s_gpu.rc.alpha_ocw[0] = 0x00000D00u;
    s_gpu.rc.color_icw[1] = 0xCDC80000u;
    s_gpu.rc.alpha_icw[1] = 0xDDD81010u;
    s_gpu.rc.color_ocw[1] = 0x000000C0u;
    s_gpu.rc.alpha_ocw[1] = 0x000000C0u;
    s_gpu.rc.factor0[0] = 0x20102030u;
    s_gpu.fog_enable = 1;
    s_gpu.fog_mode = 0x2601;
    s_gpu.fog_param[0] = 1.2f;
    s_gpu.fog_param[1] = -0.9f;
    s_gpu.fog_color = 0x00406080u;
    s_gpu.alpha_test = 1;
    s_gpu.alpha_func = 0x204;
    s_gpu.alpha_ref = 0x40;
    vertex(0, 0, 0, 0, 1, 0.0f, 0.0f, 0.6f, 0.5f, 0.4f, 1.0f);
    vertex(1, W, 0, 0, 1, 1.0f, 0.0f, 0.6f, 0.7f, 0.4f, 1.0f);
    vertex(2, 0, H, 0, 1, 0.0f, 1.0f, 0.3f, 0.5f, 0.8f, 1.0f);
    s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
    vertex(5, W, H, 0, 1, 1.0f, 1.0f, 0.9f, 0.2f, 0.4f, 1.0f);
}

/* Render to a texture on the GPU, then sample it as a linear texture. The
 * GPU samples the target in place -- unless the CPU wrote texels into it
 * after the draw (menu text, g041): then it must sync and see them.
 * mode 2: the second pass's target overlaps another dirty surface, so its
 * overlap sync writes RT back between the decision and the draw (g042). */
static int case_render_to_texture(int mode)
{
    int cpu_write = mode == 1;
    static const char *names[] = {"render-to-texture", "render-to-texture, CPU text",
                                  "render-to-texture, synced"};
    uint32_t *target = surface(COLOR);
    unsigned bad = 0;
    uint64_t rtt0, tex_syncs0;
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    case_textured_blend();
    s_gpu.blend_enable = 0;
    s_gpu.color_offset = RT;
    fill_noise(RT, W * H * 4, 5);
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    if (mode == 2) {
        /* A dirty 32-row surface inside COLOR's rows. */
        s_gpu.color_offset = COLOR + 64 * W * 4;
        s_gpu.clip_h = 32;
        if (!scene_program_draw(6))
            return 0;
        s_gpu.clip_h = H;
        s_gpu.color_offset = RT;
    }
    if (!scene_program_draw(6))
        return 0;
    if (cpu_write)
        for (uint32_t y = 100; y < 120; ++y)
            for (uint32_t x = 30; x < 90; ++x)
                surface(RT)[y * W + x] = 0xFFC8C8C8u;
    /* Second pass reads RT as LIN_A8R8G8B8 in texel coordinates. */
    s_gpu.color_offset = COLOR;
    s_gpu.texs[0] = (Texture){ .valid = 1, .color = 0x12, .width = W, .height = H,
                               .pitch = W * 4, .offset = RT, .filter = 0x01012000u };
    s_gpu.rc.color_icw[0] = 0xC8200000u;          /* t0 * 1 */
    s_gpu.rc.alpha_icw[0] = 0xD8301000u;
    for (uint32_t i = 0; i < 6; ++i) {
        s_xf[i].tex[0][0] = s_xf[i].pos[0];
        s_xf[i].tex[0][1] = s_xf[i].pos[1];
    }
    rtt0 = s_scene_rtt;
    tex_syncs0 = s_scene_tex_syncs;
    if (!scene_program_draw(6))
        return 0;
    /* RT is still only on the GPU: the draw samples it there, no readback. */
    if (s_scene_rtt != rtt0 + !cpu_write || s_scene_tex_syncs != tex_syncs0 + !!cpu_write) {
        fprintf(stderr, "  RTT: expected a GPU-side read (rtt %llu, texture syncs %llu)\n",
                (unsigned long long)(s_scene_rtt - rtt0),
                (unsigned long long)(s_scene_tex_syncs - tex_syncs0));
        return 0;
    }
    scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_DROP_COLOR);
    for (unsigned p = 0; p < W * H; ++p)
        if (target[p] != (surface(RT)[p] | 0u) && bad++ < 4)
            fprintf(stderr, "  RTT pixel %u,%u copy %08x source %08x\n", p % W, p / W,
                    target[p], surface(RT)[p]);
    if (cpu_write)
        for (uint32_t y = 100; y < 120; ++y)
            for (uint32_t x = 30; x < 90; ++x)
                bad += target[y * W + x] != 0xFFC8C8C8u;
    printf("%-28s copied pixels differing %u\n", names[mode], bad);
    return cpu_write ? !bad : bad <= W * H / 100;
}

/* A surface whose clip reaches over another one but whose draws stay in its
 * top rows (Mission 00's 640x480 scene under a 1024-row clip): the two must
 * not count as overlapping, and both keep their pixels. */
static int case_tight_rows(void)
{
    char line[512];
    unsigned lost_a = 0, lost_b = 0;
    uint32_t b_at = COLOR + 128 * W * 4;
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    base_state(COLOR);
    s_gpu.rc.stage_program = 0;
    s_gpu.rc.color_icw[0] = 0xC4200000u;          /* v0 * 1 */
    s_gpu.rc.alpha_icw[0] = 0xD4301000u;
    fill_noise(COLOR, W * H * 4, 21);
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    s_scene->stats(line, sizeof line);              /* reset the counters */
    /* B: blue over its first 32 rows. */
    s_gpu.color_offset = b_at;
    s_gpu.clip_h = 64;
    vertex(0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1);
    vertex(1, W, 0, 0, 1, 0, 0, 0, 0, 1, 1);
    vertex(2, 0, 32, 0, 1, 0, 0, 0, 0, 1, 1);
    s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
    vertex(5, W, 32, 0, 1, 0, 0, 0, 0, 1, 1);
    s_xf_unique = 0;
    if (!scene_program_draw(6))
        return 0;
    /* A: red over rows 0-63, clip H rows -- which would reach B. */
    s_gpu.color_offset = COLOR;
    s_gpu.clip_h = H;
    vertex(0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1);
    vertex(1, W, 0, 0, 1, 0, 0, 1, 0, 0, 1);
    vertex(2, 0, 64, 0, 1, 0, 0, 1, 0, 0, 1);
    s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
    vertex(5, W, 64, 0, 1, 0, 0, 1, 0, 0, 1);
    if (!scene_program_draw(6))
        return 0;
    s_scene->stats(line, sizeof line);
    scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_DROP_COLOR);
    for (uint32_t x = 0; x < W; ++x) {
        lost_a += (surface(COLOR)[10 * W + x] & 0x00FFFFFFu) != 0x00FF0000u;
        lost_b += (surface(b_at)[10 * W + x] & 0x00FFFFFFu) != 0x000000FFu;
    }
    printf("%-28s red lost %u, blue lost %u, %s\n", "tight rows, no overlap",
           lost_a, lost_b, strstr(line, "overlap_syncs=0 ") ? "no overlap sync" : "OVERLAP SYNC");
    return !lost_a && !lost_b && strstr(line, "overlap_syncs=0 ") != NULL;
}

/* GPU clears, compared with the CPU clear of the same rectangle. */
static int case_clears(void)
{
    uint32_t *target = surface(COLOR);
    unsigned bad = 0;
    base_state(COLOR);
    s_gpu.clear_color = 0x80112233u;
    s_gpu.clear_rect_valid = 3;
    s_gpu.clear_x_min = 17; s_gpu.clear_x_max = 200;
    s_gpu.clear_y_min = 30; s_gpu.clear_y_max = 140;
    nv2a_set_scene_backend(NULL);
    fill_noise(COLOR, W * H * 4, 7);
    clear_surface(0xF0);
    memcpy(reference, target, sizeof(reference));
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    fill_noise(COLOR, W * H * 4, 7);
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR);
    clear_surface(0xF0);
    scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_DROP_COLOR);
    for (unsigned p = 0; p < W * H; ++p)
        if (reference[p] != target[p] && bad++ < 4)
            fprintf(stderr, "  clear pixel %u,%u CPU %08x GPU %08x\n", p % W, p / W,
                    reference[p], target[p]);
    s_gpu.clear_rect_valid = 0;
    printf("%-28s differing pixels %u\n", "partial colour clear", bad);
    return bad == 0;
}

/* The guest CPU writes into a surface the GPU holds (bitmap-font text drawn
 * into the back buffer after the 3D draws). The flip readback must keep those
 * pixels: they are newer than the GPU copy. Pixels the CPU left alone take
 * the GPU result, and a later draw must see the CPU pixels too. */
static int case_cpu_write_survives_readback(void)
{
    uint32_t *target = surface(COLOR);
    unsigned lost = 0, gpu_lost = 0, later_lost = 0;
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    base_state(COLOR);
    s_gpu.rc.stage_program = 0;
    s_gpu.rc.color_icw[0] = 0xC4200000u;          /* v0 * 1 */
    s_gpu.rc.alpha_icw[0] = 0xD4301000u;
    fill_noise(COLOR, W * H * 4, 11);
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    /* Opaque red over the top half. */
    vertex(0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1);
    vertex(1, W, 0, 0, 1, 0, 0, 1, 0, 0, 1);
    vertex(2, 0, H / 2, 0, 1, 0, 0, 1, 0, 0, 1);
    s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
    vertex(5, W, H / 2, 0, 1, 0, 0, 1, 0, 0, 1);
    s_xf_unique = 0;
    if (!scene_program_draw(6))
        return 0;
    /* "Caption" glyph block written by the CPU below the draw, and one
     * inside the drawn area after the draw. */
    for (uint32_t y = 200; y < 220; ++y)
        for (uint32_t x = 60; x < 190; ++x)
            target[y * W + x] = 0xFFC8C8C8u;
    for (uint32_t y = 40; y < 50; ++y)
        for (uint32_t x = 10; x < 30; ++x)
            target[y * W + x] = 0xFF00FF00u;
    scene_sync(NV2A_SCENE_READ_COLOR);              /* mid-frame readback */
    /* Another GPU draw over the bottom-left corner, away from the glyphs. */
    vertex(0, 0, 230, 0, 1, 0, 0, 0, 0, 1, 1);
    vertex(1, 40, 230, 0, 1, 0, 0, 0, 0, 1, 1);
    vertex(2, 0, H, 0, 1, 0, 0, 0, 0, 1, 1);
    s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
    vertex(5, 40, H, 0, 1, 0, 0, 0, 0, 1, 1);
    if (!scene_program_draw(6))
        return 0;
    scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_DROP_COLOR | NV2A_SCENE_FLIP);
    for (uint32_t y = 200; y < 220; ++y)
        for (uint32_t x = 60; x < 190; ++x)
            lost += target[y * W + x] != 0xFFC8C8C8u;
    for (uint32_t y = 40; y < 50; ++y)
        for (uint32_t x = 10; x < 30; ++x)
            lost += target[y * W + x] != 0xFF00FF00u;
    for (uint32_t x = 40; x < W; ++x)
        gpu_lost += (target[100 * W + x] & 0x00FFFFFFu) != 0x00FF0000u;
    for (uint32_t y = 232; y < H; ++y)
        later_lost += (target[y * W + 20] & 0x00FFFFFFu) != 0x000000FFu;
    printf("%-28s CPU pixels lost %u, GPU pixels lost %u, later draw lost %u\n",
           "CPU write after GPU draw", lost, gpu_lost, later_lost);
    return !lost && !gpu_lost && !later_lost;
}

/* The menu's pattern: every frame a full GPU clear, a GPU draw, then the
 * same caption written by the CPU, then the flip. From the second frame on
 * memory already holds the caption, so only clearing memory with the GPU
 * clear lets the readback see the CPU's write. */
static int case_repeated_cpu_caption(void)
{
    uint32_t *target = surface(COLOR);
    unsigned lost = 0, stale = 0;
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    base_state(COLOR);
    s_gpu.rc.stage_program = 0;
    s_gpu.rc.color_icw[0] = 0xC4200000u;
    s_gpu.rc.alpha_icw[0] = 0xD4301000u;
    s_gpu.clear_color = 0xFF000000u;
    s_gpu.clear_rect_valid = 0;
    fill_noise(COLOR, W * H * 4, 13);
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    for (int frame = 0; frame < 3; ++frame) {
        clear_surface(0xF0);
        vertex(0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1);
        vertex(1, 100, 0, 0, 1, 0, 0, 0, 0, 1, 1);
        vertex(2, 0, 100, 0, 1, 0, 0, 0, 0, 1, 1);
        s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
        vertex(5, 100, 100, 0, 1, 0, 0, 0, 0, 1, 1);
        s_xf_unique = 0;
        if (!scene_program_draw(6))
            return 0;
        if (frame < 2)
            for (uint32_t y = 200; y < 220; ++y)
                for (uint32_t x = 60; x < 190; ++x)
                    target[y * W + x] = 0xFF9B9B9Bu;
        scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_DROP_COLOR | NV2A_SCENE_FLIP);
        for (uint32_t y = 200; y < 220; ++y)
            for (uint32_t x = 60; x < 190; ++x) {
                if (frame < 2)
                    lost += target[y * W + x] != 0xFF9B9B9Bu;
                else
                    stale += target[y * W + x] != 0xFF000000u;   /* not written: cleared */
            }
    }
    printf("%-28s caption pixels lost %u, stale after stop %u\n",
           "repeated CPU caption", lost, stale);
    return !lost && !stale;
}

/* ZPASS pixel counting: the GPU's occlusion query against the CPU's count,
 * for a colour draw and a depth-only draw under LESS, with the second draw
 * partly hidden by the first. */
static int case_zpass_count(void)
{
    uint32_t cpu[2], gpu[2];
    float *z = zbuf_for(ZETA, 1);
    for (int pass = 0; pass < 2; ++pass) {
        nv2a_set_scene_backend(pass ? xbox_vulkan_scene_backend() : NULL);
        case_depth_perspective();
        s_gpu.zpass_enable = 1;
        s_gpu.zpass_count = 0;
        fill_noise(COLOR, W * H * 4, 21);
        for (size_t i = 0; i < (size_t)NV_ZBUF_W * NV_ZBUF_H; ++i)
            z[i] = 16777215.0f;
        s_scene_cpu_zpass = 0;
        if (pass) {
            s_scene_used = 1;
            s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
        }
        s_xf_unique = 0;
        if (pass) {
            if (!scene_program_draw(6) || s_scene_cpu_zpass) {
                fprintf(stderr, "zpass: GPU path refused the counted draw\n");
                return 0;
            }
            scene_zpass_collect();
        } else {
            cpu_draw(6);
        }
        (pass ? gpu : cpu)[0] = s_gpu.zpass_count;
        /* Depth-only second draw, shifted, partly behind the first. */
        s_gpu.color_mask = 0;
        s_gpu.zpass_count = 0;
        for (int i = 0; i < 6; ++i) {
            s_xf[i].pos[0] += 37.0f;
            s_xf[i].pos[2] *= 0.9f;
        }
        if (pass) {
            if (!scene_program_draw(6))
                return 0;
            scene_zpass_collect();
            scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_READ_DEPTH
                       | NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
        } else {
            cpu_draw(6);
        }
        (pass ? gpu : cpu)[1] = s_gpu.zpass_count;
    }
    s_gpu.zpass_enable = 0;
    printf("%-28s CPU %u + %u samples, GPU %u + %u\n", "zpass occlusion count",
           cpu[0], cpu[1], gpu[0], gpu[1]);
    for (int i = 0; i < 2; ++i) {
        uint32_t d = cpu[i] > gpu[i] ? cpu[i] - gpu[i] : gpu[i] - cpu[i];
        if (!cpu[i] || d > cpu[i] / 100 + 4)
            return 0;
    }
    return 1;
}

/* CLEAR_REPORT_VALUE between two counted draws: the backend discards the
 * first draw's queries without a submit, and the collected count is the
 * second draw's alone, as on the CPU. */
static int case_zpass_discard(void)
{
    uint32_t cpu = 0, gpu = 0;
    int discard_submitted = -1;
    float *z = zbuf_for(ZETA, 1);
    for (int pass = 0; pass < 2; ++pass) {
        nv2a_set_scene_backend(pass ? xbox_vulkan_scene_backend() : NULL);
        case_depth_perspective();
        s_gpu.zpass_enable = 1;
        s_gpu.zpass_count = 0;
        fill_noise(COLOR, W * H * 4, 29);
        for (size_t i = 0; i < (size_t)NV_ZBUF_W * NV_ZBUF_H; ++i)
            z[i] = 16777215.0f;
        s_scene_cpu_zpass = 0;
        s_xf_unique = 0;
        if (pass) {
            s_scene_used = 1;
            s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
            if (!scene_program_draw(6) || s_scene_cpu_zpass)
                return 0;
            discard_submitted = s_scene->sync(scene_host(), NV2A_SCENE_ZPASS_DISCARD);
        } else {
            cpu_draw(6);
        }
        s_gpu.zpass_count = 0;
        for (int i = 0; i < 6; ++i) {
            s_xf[i].pos[0] += 37.0f;
            s_xf[i].pos[2] *= 0.9f;
        }
        if (pass) {
            if (!scene_program_draw(6))
                return 0;
            scene_zpass_collect();
            scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_READ_DEPTH
                       | NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
            gpu = s_gpu.zpass_count;
        } else {
            cpu_draw(6);
            cpu = s_gpu.zpass_count;
        }
    }
    s_gpu.zpass_enable = 0;
    printf("%-28s CPU %u, GPU %u, discard submitted %d\n", "zpass discard, then count",
           cpu, gpu, discard_submitted);
    return cpu && discard_submitted == 0
        && (cpu > gpu ? cpu - gpu : gpu - cpu) <= cpu / 100 + 4;
}

/* Mission 00's world pattern: a counted colour draw, then the count is
 * collected (GET_REPORT) before anything else is drawn, then the frame is
 * read back. The collect's submit must not cost the readback its colour. */
static int case_zpass_collect_keeps_colour(void)
{
    static uint32_t ref[W * H];
    uint32_t *target = surface(COLOR);
    float *z = zbuf_for(ZETA, 1);
    unsigned bad = 0;
    for (int pass = 0; pass < 2; ++pass) {
        nv2a_set_scene_backend(pass ? xbox_vulkan_scene_backend() : NULL);
        case_depth_perspective();
        s_gpu.zpass_enable = 1;
        s_gpu.zpass_count = 0;
        fill_noise(COLOR, W * H * 4, 23);
        for (size_t i = 0; i < (size_t)NV_ZBUF_W * NV_ZBUF_H; ++i)
            z[i] = 16777215.0f;
        s_xf_unique = 0;
        if (pass) {
            s_scene_used = 1;
            s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
            s_scene_cpu_zpass = 0;
            if (!scene_program_draw(6) || s_scene_cpu_zpass)
                return 0;
            scene_zpass_collect();
            scene_sync(NV2A_SCENE_READ_COLOR | NV2A_SCENE_READ_DEPTH
                       | NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
            for (size_t i = 0; i < (size_t)W * H; ++i) {
                uint32_t a = ref[i], b = target[i], m = 0;
                for (int c = 0; c < 24; c += 8) {
                    int v = (int)((a >> c) & 255) - (int)((b >> c) & 255);
                    if ((uint32_t)(v < 0 ? -v : v) > m) m = (uint32_t)(v < 0 ? -v : v);
                }
                bad += m > 8;
            }
        } else {
            cpu_draw(6);
            memcpy(ref, target, sizeof ref);
        }
    }
    s_gpu.zpass_enable = 0;
    printf("%-28s %u of %u pixels differ after the count is collected\n",
           "zpass collect, then readback", bad, W * H);
    return bad < (unsigned)(W * H / 1000);
}

/* A mid-frame READ_SMALL sync writes the small 128x128 probe target back
 * (matching the CPU) and leaves the large target on the GPU, still dirty;
 * a second READ_SMALL with nothing small dirty reports that it did nothing;
 * a full READ_COLOR then writes the large target back too. */
static int case_read_small(void)
{
    enum { PW = 128, PH = 128 };
    static uint32_t ref_probe[PW * PH], ref_frame[W * H], noise_frame[W * H];
    uint32_t *frame = surface(COLOR), *probe = surface(RT);
    unsigned bad_probe = 0, frame_written = 0, bad_frame = 0;
    int second = -1;
    for (int pass = 0; pass < 2; ++pass) {
        nv2a_set_scene_backend(pass ? xbox_vulkan_scene_backend() : NULL);
        fill_noise(COLOR, W * H * 4, 31);
        fill_noise(RT, PW * PH * 4, 37);
        memcpy(noise_frame, frame, sizeof noise_frame);
        if (pass) {
            s_scene_used = 1;
            s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
        }
        case_textured_blend();
        if (pass) {
            if (!scene_program_draw(6))
                return 0;
        } else {
            cpu_draw(6);
        }
        s_gpu.color_offset = RT;
        s_gpu.pitch = PW * 4;
        s_gpu.clip_w = PW;
        s_gpu.clip_h = PH;
        if (pass) {
            if (!scene_program_draw(6))
                return 0;
            s_scene->sync(scene_host(), NV2A_SCENE_READ_SMALL);
            for (size_t i = 0; i < (size_t)PW * PH; ++i)
                bad_probe += probe[i] != ref_probe[i]
                    && abs((int)(probe[i] & 255) - (int)(ref_probe[i] & 255)) > 8;
            for (size_t i = 0; i < (size_t)W * H; ++i)
                frame_written += frame[i] != noise_frame[i];
            second = s_scene->sync(scene_host(), NV2A_SCENE_READ_SMALL);
            s_scene->sync(scene_host(), NV2A_SCENE_READ_COLOR | NV2A_SCENE_DROP_COLOR
                                         | NV2A_SCENE_DROP_DEPTH);
            for (size_t i = 0; i < (size_t)W * H; ++i)
                bad_frame += frame[i] != ref_frame[i]
                    && abs((int)(frame[i] & 255) - (int)(ref_frame[i] & 255)) > 8;
        } else {
            cpu_draw(6);
            memcpy(ref_probe, probe, sizeof ref_probe);
            memcpy(ref_frame, frame, sizeof ref_frame);
        }
    }
    printf("%-28s probe differ %u, frame written early %u, idle sync %d, frame differ %u\n",
           "READ_SMALL probe readback", bad_probe, frame_written, second, bad_frame);
    return bad_probe < PW * PH / 100 && frame_written == 0 && second == 0
        && bad_frame < W * H / 100;
}

/* Solid colour over a 128x128 target at `at` (pitch 512). */
static int draw_small_solid(uint32_t at, float r, float g, float b)
{
    base_state(at);
    s_gpu.pitch = 128 * 4;
    s_gpu.clip_w = s_gpu.clip_h = 128;
    s_gpu.rc.stage_program = 0;
    s_gpu.rc.color_icw[0] = 0xC4200000u;          /* v0 * 1 */
    s_gpu.rc.alpha_icw[0] = 0xD4301000u;
    vertex(0, 0, 0, 0, 1, 0, 0, r, g, b, 1);
    vertex(1, 128, 0, 0, 1, 0, 0, r, g, b, 1);
    vertex(2, 0, 128, 0, 1, 0, 0, r, g, b, 1);
    s_xf[3] = s_xf[2]; s_xf[4] = s_xf[1];
    vertex(5, 128, 128, 0, 1, 0, 0, r, g, b, 1);
    s_xf_unique = 0;
    return scene_program_draw(6);
}

/* A semaphore reads small targets back for the CPU (the lighting probe).
 * One a draw has sampled as a texture is the GPU's own and stays there;
 * one never sampled is still written back. */
static int case_read_small_skips_sampled(void)
{
    enum { B = 0x1E0000 };
    unsigned a_written = 0, b_wrong = 0, a_wrong = 0;
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    s_scene_used = 1;
    s_scene->sync(scene_host(), NV2A_SCENE_DROP_COLOR | NV2A_SCENE_DROP_DEPTH);
    fill_noise(RT, 128 * 128 * 4, 41);
    fill_noise(B, 128 * 128 * 4, 43);
    if (!draw_small_solid(RT, 1, 0, 0))
        return 0;
    /* As in Mission 00, a semaphore cleans A before anything samples it. */
    s_scene->sync(scene_host(), NV2A_SCENE_READ_SMALL);
    /* A draw samples A (RT) as a linear texture. */
    case_textured_blend();
    s_gpu.blend_enable = 0;
    s_gpu.texs[0] = (Texture){ .valid = 1, .color = 0x12, .width = 128, .height = 128,
                               .pitch = 128 * 4, .offset = RT, .filter = 0x01012000u };
    s_xf_unique = 0;
    if (!scene_program_draw(6))
        return 0;
    if (!draw_small_solid(RT, 0, 1, 0) || !draw_small_solid(B, 0, 0, 1))
        return 0;
    {
        static uint32_t before[128 * 128];
        memcpy(before, surface(RT), sizeof before);
        s_scene->sync(scene_host(), NV2A_SCENE_READ_SMALL);
        a_written = memcmp(before, surface(RT), sizeof before) != 0;
    }
    for (unsigned i = 0; i < 128 * 128; ++i)
        b_wrong += (surface(B)[i] & 0x00FFFFFFu) != 0x000000FFu;
    s_scene->sync(scene_host(), NV2A_SCENE_READ_COLOR | NV2A_SCENE_DROP_COLOR);
    for (unsigned i = 0; i < 128 * 128; ++i)
        a_wrong += (surface(RT)[i] & 0x00FFFFFFu) != 0x0000FF00u;
    printf("%-28s unsampled wrong %u, sampled written early %u, sampled wrong later %u\n",
           "READ_SMALL skips sampled", b_wrong, a_written, a_wrong);
    return !b_wrong && !a_written && !a_wrong;
}

int main(void)
{
    LARGE_INTEGER hz, t0, t1;
    _putenv("RECOMP_RASTER_THREADS=8");
    HWND window = CreateWindowExA(0, "STATIC", "Vulkan scene fixture", WS_OVERLAPPEDWINDOW,
                                  0, 0, W, H, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!window || !xbox_vulkan_presenter_start(window, W, H))
        return 2;
    fill_noise(TEX, 128 * 128 * 4, 1777);
    fill_noise(DXT, 16 * 16 * 8, 4242);
    int ok = 1;
    ok &= run_case("textured bilinear blend", case_textured_blend, 6, COLOR, 0);
    ok &= run_case("perspective depth LESS", case_depth_perspective, 6, COLOR, 1);
    s_zinit = 3.4e38f;
    ok &= run_case("far plane, untouched depth", case_far_plane_fresh_depth, 6, COLOR, 1);
    s_zinit = 16777215.0f;
    ok &= run_case("near-plane clip", case_near_clip, 3, COLOR, 0);
    ok &= run_case("DXT1 fog alpha-test", case_dxt_fog, 6, COLOR, 0);
    ok &= case_render_to_texture(0);
    ok &= case_render_to_texture(1);
    ok &= case_render_to_texture(2);
    ok &= case_clears();
    ok &= case_tight_rows();
    ok &= case_cpu_write_survives_readback();
    ok &= case_repeated_cpu_caption();
    ok &= case_zpass_count();
    ok &= case_zpass_discard();
    ok &= case_zpass_collect_keeps_colour();
    ok &= case_read_small();
    ok &= case_read_small_skips_sampled();

    /* Throughput: 2000 small textured draws, then one readback. */
    QueryPerformanceFrequency(&hz);
    nv2a_set_scene_backend(xbox_vulkan_scene_backend());
    case_textured_blend();
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < 2000; ++i) {
        s_gpu.blend_color = (uint32_t)i;
        scene_program_draw(6);
    }
    QueryPerformanceCounter(&t1);
    printf("2000 full-surface textured draws recorded: %.2f ms\n",
           (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)hz.QuadPart);
    scene_flip();
    QueryPerformanceCounter(&t0);
    {
        char line[512];
        s_scene->stats(line, sizeof line);
        printf("flip: %.2f ms; %s\n",
               (double)(t0.QuadPart - t1.QuadPart) * 1000.0 / (double)hz.QuadPart, line);
    }
    nv2a_set_scene_backend(NULL);
    xbox_vulkan_presenter_stop();
    DestroyWindow(window);
    puts(ok ? "Vulkan scene renderer matched the software rasteriser" : "MISMATCH");
    return ok ? 0 : 1;
}
