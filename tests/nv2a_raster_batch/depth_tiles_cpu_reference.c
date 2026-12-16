/* Include the executor so this test can call its private raster kernel. */
#include "nv2a_pb_exec.c"
#include "nv2a_depth_tiles.h"

#ifdef NV2A_TEXTURED_COLOR
#include "depth_tiles_color_fixture.h"
static uint32_t *fixture_target;
static uint64_t fixture_pixels, fixture_depth_fail;
static uint32_t fixture_max_rgb;
static unsigned backend_calls;

static int probe_textured_backend(const Nv2aTexturedBatch *batch, Nv2aTexturedBatchResult *result)
{
    ++backend_calls;
    if (batch->triangle_count != 3 || batch->color != (uint8_t *)fixture_target
        || batch->texture_width != s_gpu.texs[0].width || batch->texture_height != s_gpu.texs[0].height
        || batch->texture_format != s_gpu.texs[0].color
        || batch->linear_filter != (((s_gpu.texs[0].filter >> 24) & 0xFu) == 2)
        || batch->depth_stride != NV_ZBUF_W || !batch->depth_test || !batch->depth_write
        || batch->attributes[0].texcoord[1][3] != 0.5f
        || memcmp(batch->texture, batch->texture_format == 0x0C ? fixture_dxt1 : fixture_texture,
                  sizeof(fixture_texture)) != 0)
        return 0;
    result->pixels = 7;
    result->depth_fail = 11;
    result->pixel_max = 0xFFFF0000u;
    result->zpass = 13;
    return 1;
}

void set_depth_color_fixture(uint32_t *color, uint32_t stride, int linear, int dxt1, int fog)
{
    fixture_target = color;
    fixture_pixels = fixture_depth_fail = 0;
    fixture_max_rgb = 0;
    s_surface = (uint8_t *)color;
    s_gpu.pitch = stride * 4;
    s_gpu.texs[0] = (Texture){.valid=1, .offset=0x9100, .width=2, .height=2,
                              .pitch=8, .color=0x12, .addr_u=3, .addr_v=3,
                              .filter=linear ? 0x02020000u : 0x01010000u};
    if (dxt1) {
        s_gpu.texs[0].width = 8;
        s_gpu.texs[0].height = 4;
        s_gpu.texs[0].pitch = 0;
        s_gpu.texs[0].color = 0x0C;
        s_gpu.texs[0].addr_u = 1;
    }
    memcpy((uint8_t *)xbox_GetMemoryOffset() + 0x9100,
           dxt1 ? fixture_dxt1 : fixture_texture, sizeof(fixture_texture));
    s_gpu.rc_seen = 1;
    s_gpu.rc.control = 0x00011101;
    s_gpu.rc.stage_program = 1;
    s_gpu.rc.color_icw[0] = 0xC4C80000u;
    s_gpu.rc.alpha_icw[0] = 0xD4D81010u;
    s_gpu.rc.color_ocw[0] = s_gpu.rc.alpha_ocw[0] = 0xC0u;
    s_gpu.rc.final0 = 0x200C0000u;
    s_gpu.rc.final1 = 0x00001C80u;
    if (fog) {
        s_gpu.rc.control = 0x00011102u;
        s_gpu.rc.color_icw[0] = 0xC420C120u;
        s_gpu.rc.alpha_icw[0] = 0xD430D130u;
        s_gpu.rc.color_ocw[0] = s_gpu.rc.alpha_ocw[0] = 0xD00u;
        s_gpu.rc.color_icw[1] = 0xCDC80000u;
        s_gpu.rc.alpha_icw[1] = 0xDDD81010u;
        s_gpu.rc.color_ocw[1] = s_gpu.rc.alpha_ocw[1] = 0xC0u;
        s_gpu.rc.final0 = 0x130C0305u;
        s_gpu.rc.factor0[0] = FIXTURE_FOG_FACTOR;
        s_gpu.fog_color = FIXTURE_FOG_COLOR;
        if (fog == 2) {
            s_gpu.rc.stage_program = 0x41u;
            s_gpu.rc.color_icw[0] = 0xC4C920C1u;
            s_gpu.rc.alpha_icw[0] = 0xD4D930D1u;
            s_gpu.rc.color_ocw[1] = s_gpu.rc.alpha_ocw[1] = 0x000100C0u;
            s_gpu.rc.final1 = 0x00001380u;
            s_gpu.texs[1] = (Texture){.valid=1, .offset=0x9140, .width=4, .height=4,
                                      .pitch=8, .color=0x31, .addr_u=3, .addr_v=3,
                                      .filter=0x01010000u};
            memset((uint8_t *)xbox_GetMemoryOffset() + 0x9140, 0x64, 32);
        }
    }
}

void get_depth_color_counts(uint64_t *pixels, uint64_t *depth_fail, uint32_t *max_rgb)
{
    *pixels = fixture_pixels;
    *depth_fail = fixture_depth_fail;
    *max_rgb = fixture_max_rgb;
    fixture_pixels = fixture_depth_fail = 0;
    fixture_max_rgb = 0;
}
#endif

int draw_depth_cpu_reference(const Nv2aDepthTriangle *triangles, uint32_t count, float *depth,
                             uint32_t *zpass)
{
    XfTri batch[64] = {0};
    XfCount counters = {0};
    uint64_t area = 0;
    if (!count || count > sizeof(batch) / sizeof(batch[0]) || raster_pool_size() != 8)
        return 0;
    s_gpu.depth_test = 1;
    s_gpu.depth_mask = 1;
    s_gpu.depth_func = 0x203;
    s_gpu.color_mask = 0;
    s_gpu.alpha_test = 0;
    s_gpu.zpass_enable = zpass != NULL;
#ifdef NV2A_TEXTURED_COLOR
    Nv2aVshOutput vertices[3][3] = {0};
    if (fixture_target) {
        if (count != 3) return 0;
        s_gpu.color_mask = 0x01010101u;
    }
#endif
    for (uint32_t i = 0; i < count; ++i) {
        const Nv2aDepthTriangle *input = &triangles[i];
        XfTri *triangle = &batch[i];
        triangle->a = input->a;
        triangle->b = input->b;
        triangle->c = input->c;
        triangle->minx = input->bounds[0];
        triangle->miny = input->bounds[1];
        triangle->maxx = input->bounds[2];
        triangle->maxy = input->bounds[3];
        triangle->inv_area = input->inv_area;
        triangle->zb = depth;
        triangle->depth_only = 1;
#ifdef NV2A_TEXTURED_COLOR
        if (fixture_target) {
            triangle->depth_only = 0;
            triangle->textured = triangle->use_rc = 1;
            triangle->bpp = 4;
            triangle->mem = (uint8_t *)xbox_GetMemoryOffset();
            triangle->va = &vertices[i][0];
            triangle->vb = &vertices[i][1];
            triangle->vc = &vertices[i][2];
            for (unsigned j = 0; j < 3; ++j) {
                const float *tc = fixture_attributes[i].texcoord[j];
                memcpy(vertices[i][j].d0, fixture_attributes[i].diffuse[j], 4 * sizeof(float));
                memcpy(vertices[i][j].d1, fixture_attributes[i].specular[j], 4 * sizeof(float));
                triangle->vfog[j] = fixture_attributes[i].fog[j];
                triangle->stc[j][0][0] = tc[0];
                triangle->stc[j][0][1] = tc[1];
                triangle->stc[j][0][3] = tc[2];
                triangle->iw[j] = tc[3];
            }
            nv2a_rc_unpack(s_gpu.fog_color, triangle->fogc);
            float blue = triangle->fogc[0];
            triangle->fogc[0] = triangle->fogc[2];
            triangle->fogc[2] = blue;
        }
#endif
        area += (uint64_t)(triangle->maxx - triangle->minx) * (triangle->maxy - triangle->miny);
    }
#ifdef NV2A_TEXTURED_COLOR
    if (fixture_target) {
        static int checked;
        if (!checked) {
            XfCount probe = {0};
            s_gpu.clip_h = batch[0].maxy;
            memcpy(s_xf_queue_tris, batch, count * sizeof(batch[0]));
            s_xf_queue_count = (int)count;
            s_xf_queue_area = area;
            nv2a_set_textured_batch_backend(probe_textured_backend);
            s_gpu.alpha_test = 1;
            int expected_declines = xf_submit_textured_queue(&probe) == XF_BATCH_PIXEL_OP;
            s_gpu.alpha_test = 0;
            if (s_gpu.rc.stage_program == 0x41u) {
                s_gpu.texs[1].color = 0x12;
                expected_declines &= xf_submit_textured_queue(&probe) == XF_BATCH_FORMAT;
                s_gpu.texs[1].color = 0x31;
                s_gpu.texs[1].filter = 0x02020000u;
                expected_declines &= xf_submit_textured_queue(&probe) == XF_BATCH_SAMPLER;
                s_gpu.texs[1].filter = 0x01010000u;
            }
            XfBatchOutcome outcome = xf_submit_textured_queue(&probe);
            nv2a_set_textured_batch_backend(NULL);
            s_xf_queue_count = 0;
            s_xf_queue_area = 0;
            int bilinear = ((s_gpu.texs[0].filter >> 24) & 0xFu) == 2;
            int expected_accept = !bilinear || (s_gpu.texs[0].color == 0x0C
                && s_gpu.rc.stage_program == 1 && s_gpu.rc.final0 == 0x130C0305u);
            if (!expected_declines
                || outcome != (expected_accept ? XF_BATCH_ACCEPTED : XF_BATCH_SAMPLER)
                || backend_calls != (unsigned)expected_accept)
                return 0;
            if (expected_accept && (probe.pixels != 7 || probe.depth_fail != 11 || probe.zpass != 13
                                    || probe.pixel_max != 0xFFFF0000u))
                return 0;
            puts("Decoded textured queue registration, selection and counters passed");
            checked = 1;
        }
    }
#endif
    xf_rows_parallel(batch, (int)count, area, &counters);
#ifdef NV2A_TEXTURED_COLOR
    if (fixture_target) {
        fixture_pixels += counters.pixels;
        fixture_depth_fail += counters.depth_fail;
        uint32_t rgb = counters.pixel_max & 0x00FFFFFFu;
        if (rgb > fixture_max_rgb)
            fixture_max_rgb = rgb;
    }
#endif
    if (zpass)
        *zpass += counters.zpass;
    return 1;
}

int check_depth_guest_report(uint32_t gpu_count, uint32_t cpu_count)
{
    const uint32_t offset = 0x9000u;
    uint8_t *report = (uint8_t *)xbox_GetMemoryOffset() + offset;
    uint32_t result, completion;

    nv2a_pb_exec_method(0, 0x17C8, 0); /* CLEAR_REPORT_VALUE */
    if (s_gpu.zpass_count != 0)
        return 0;

    /* Simulate the visibility boundary after the fixture's queue wait. */
    s_gpu.zpass_count += gpu_count;
    nv2a_pb_exec_method(0, 0x17CC, 0); /* Disable counting before GET_REPORT. */
    memset(report, 0xFF, 16);
    nv2a_pb_exec_method(0, 0x17D0, 0x01000000u | offset);
    memcpy(&result, report + 8, sizeof(result));
    memcpy(&completion, report + 12, sizeof(completion));
    if (result != cpu_count || completion != 0)
        return 0;

    nv2a_pb_exec_method(0, 0x17C8, 0);
    memset(report, 0xFF, 16);
    nv2a_pb_exec_method(0, 0x17D0, 0x01000000u | offset);
    memcpy(&result, report + 8, sizeof(result));
    memcpy(&completion, report + 12, sizeof(completion));
    return result == 0 && completion == 0;
}
