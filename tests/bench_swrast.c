/* SPDX-License-Identifier: MIT */
/*
 * Host benchmark for the CPU rasterizer (r9200_sw_draw_tris) with an
 * egui-like frame: large flat panels plus thousands of small glyph quads,
 * bilinear-sampled from an atlas, premultiplied-alpha blending, scissor on.
 * Prints the time per frame and a checksum of the target, so a faster
 * rasterizer can be checked to draw the same pixels.
 *
 *   make bench
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "r9200_internal.h"
#include "r9200_libc.h"

extern MesaStatus r9200_create_host_drawable(int w, int h, MesaDrawable *out_drawable);
extern MesaStatus r9200_create_context(MesaDrawable drawable, const struct TagItem *tags, MesaContext *out_context);

#define RT_W 1024
#define RT_H 768
#define TEX_W 256
#define TEX_H 256

static uint32_t rng = 12345;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static float rndf(void) { return (float)(rnd() & 0xffff) / 65535.0f; }

static void quad(R9200DrawVert *v, uint32_t *idx, int base, int *nv, int *ni,
                 float x, float y, float w, float h,
                 float u0, float v0, float u1, float v1,
                 float r, float g, float b, float a)
{
    R9200DrawVert q[4] = {
        { x,     y,     0, 1, u0, v0, r, g, b, a },
        { x + w, y,     0, 1, u1, v0, r, g, b, a },
        { x + w, y + h, 0, 1, u1, v1, r, g, b, a },
        { x,     y + h, 0, 1, u0, v1, r, g, b, a },
    };
    memcpy(&v[*nv], q, sizeof(q));
    uint32_t i[6] = { base, base + 1, base + 2, base, base + 2, base + 3 };
    memcpy(&idx[*ni], i, sizeof(i));
    *nv += 4;
    *ni += 6;
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 20;
    MesaDrawable d;
    MesaContext ctx;
    r9200_srgb_init();
    if (r9200_create_host_drawable(RT_W, RT_H, &d) != MESA_STATUS_OK ||
        r9200_create_context(d, NULL, &ctx) != MESA_STATUS_OK) {
        printf("context failed\n");
        return 1;
    }

    R9200Texture tex;
    memset(&tex, 0, sizeof(tex));
    tex.width = TEX_W; tex.height = TEX_H;
    tex.rgba = malloc(TEX_W * TEX_H * 4);
    tex.mag_filter = tex.min_filter = GL_LINEAR;
    tex.wrap_s = tex.wrap_t = GL_CLAMP_TO_EDGE;
    for (int i = 0; i < TEX_W * TEX_H; i++) {
        uint8_t c = (uint8_t)rnd();
        tex.rgba[i * 4 + 0] = tex.rgba[i * 4 + 1] = tex.rgba[i * 4 + 2] = tex.rgba[i * 4 + 3] = c;
    }
    /* egui's white texel */
    memset(tex.rgba, 255, 4 * 4);

    R9200RenderTarget rt;
    memset(&rt, 0, sizeof(rt));
    rt.is_default_fbo = 1;
    rt.width = RT_W; rt.height = RT_H;
    rt.rgba = calloc(RT_W * RT_H, 4);

    enum { PANELS = 60, GLYPHS = 4000 };
    int maxv = (PANELS + GLYPHS) * 4, maxi = (PANELS + GLYPHS) * 6;
    R9200DrawVert *v = malloc(sizeof(*v) * maxv);
    uint32_t *idx = malloc(sizeof(*idx) * maxi);
    int nv = 0, ni = 0;
    for (int p = 0; p < PANELS; p++)
        quad(v, idx, nv, &nv, &ni, rndf() * 800, rndf() * 600, 40 + rndf() * 300, 20 + rndf() * 200,
             0.5f / TEX_W, 0.5f / TEX_H, 0.5f / TEX_W, 0.5f / TEX_H,
             rndf() * 0.9f, rndf() * 0.9f, rndf() * 0.9f, 0.9f);
    for (int g = 0; g < GLYPHS; g++) {
        float u0 = rndf() * 0.9f, v0 = rndf() * 0.9f;
        quad(v, idx, nv, &nv, &ni, rndf() * 1000 + 0.3f, rndf() * 750 + 0.6f, 7, 13,
             u0, v0, u0 + 7.0f / TEX_W, v0 + 13.0f / TEX_H,
             1, 1, 1, 1);
    }

    ctx->blend_enabled = GL_TRUE;
    ctx->blend_eq_rgb = ctx->blend_eq_alpha = GL_FUNC_ADD;
    ctx->blend_src_rgb = ctx->blend_src_alpha = GL_ONE;
    ctx->blend_dst_rgb = ctx->blend_dst_alpha = GL_ONE_MINUS_SRC_ALPHA;
    ctx->scissor_enabled = GL_TRUE;
    ctx->scissor_x = 8; ctx->scissor_y = 8;
    ctx->scissor_w = RT_W - 16; ctx->scissor_h = RT_H - 16;

    static const struct { const char *name; int gamma, srgb; } modes[] = {
        { "egui gamma", 0, 0 }, { "egui linear", 1, 0 },
    };
    uint8_t *ref = malloc(RT_W * RT_H * 4);
    int worst = 0;
    for (unsigned m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
        for (int pass = 0; pass < 2; pass++) {
            r9200_no_fastpath = (pass == 0);
            memset(rt.rgba, 40, RT_W * RT_H * 4);
            clock_t t0 = clock();
            for (int f = 0; f < frames; f++)
                r9200_sw_draw_tris(ctx, &rt, &tex, NULL, v, nv, idx, ni, 1, 1, modes[m].gamma, modes[m].srgb);
            double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC / frames;
            if (pass == 0) {
                memcpy(ref, rt.rgba, RT_W * RT_H * 4);
                printf("%-12s float %8.2f ms/frame\n", modes[m].name, ms);
            } else {
                int maxd = 0; long ndiff = 0;
                for (int i = 0; i < RT_W * RT_H * 4; i++) {
                    int d = rt.rgba[i] - ref[i];
                    if (d < 0) d = -d;
                    if (d) ndiff++;
                    if (d > maxd) maxd = d;
                }
                if (maxd > worst) worst = maxd;
                printf("%-12s fast  %8.2f ms/frame  max diff %d, %ld of %d bytes differ\n",
                       modes[m].name, ms, maxd, ndiff, RT_W * RT_H * 4);
            }
        }
    }
    /* frames blend on top of each other, so differences can add up; one
       frame's worth should stay within a couple of steps */
    printf("%s\n", worst <= 2 * frames + 2 ? "OK" : "TOO DIFFERENT");
    return worst <= 2 * frames + 2 ? 0 : 1;
}
