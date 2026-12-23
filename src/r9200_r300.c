/* SPDX-License-Identifier: MIT */
/*
 * Native R300 backend for the Radeon 9500-9800 family (RV350 tested), which
 * has no Warp3D driver on AmigaOS 4.1 FE.
 *
 * It draws through radeoncp.resource, the command processor interface of the
 * Radeon 2D driver, using what tools/r300/r300probe proved on the
 * PowerBook5,7 (Mobility Radeon 9700, RV350); see docs/R300.md. Registers and
 * fields are from AMD's public "R5xx Acceleration" guide and "Radeon R3xx 3D
 * Register Reference".
 *
 * What it does:
 *   - each drawable gets a VRAM bitmap (friend of the screen) that holds the
 *     colour buffer, with a texture heap in extra rows below it. Textures go
 *     into the same bitmap because locking a second VRAM bitmap while one is
 *     locked froze the machine;
 *   - triangles arrive in window coordinates with 1/w (R9200DrawVert); they
 *     go to the GPU as clip coordinates (x*w, y*w, z*w, w) through the
 *     vertex shader bypass and an identity viewport, so colours and texture
 *     coordinates are interpolated perspective-correctly;
 *   - one texture modulated by the vertex colour, or the vertex colour alone;
 *     GL blend factors and equations (no constant colour), colour mask,
 *     scissor; face culling is done on the CPU;
 *   - a 16-bit Z buffer in the same bitmap, between the colour buffer and
 *     the heap: the depth test and depth clears run on the GPU. The CPU's
 *     float depth buffer is copied over whenever a draw changes sides;
 *   - every draw locks the bitmap, submits, waits for the GPU to go idle and
 *     unlocks. Stencil and alpha tests, polygon offset and anything else not
 *     listed fall back to the CPU rasterizer.
 *
 * On when the chip is detected; MESA_R9200_R300=0 turns it off.
 */
#include "r9200_internal.h"
#include "r9200_libc.h"

#ifdef __amigaos4__
#include <exec/exec.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <resources/radeoncp.h>

extern struct ExecIFace      *IExec;
extern struct DOSIFace       *IDOS;
extern struct GraphicsIFace  *IGraphics;
extern struct IntuitionIFace *IIntuition;

static struct RadeonCPRes *s_res;
static radeon_dev          s_dev;
static int                 s_reset_done;
static uint32_t            s_heap_gen = 1;

/* texture heap below the colour buffer: up to this many bytes */
#define R300_HEAP_BYTES   (4u * 1024u * 1024u)
#define R300_MAX_TEX      2048
/* the scan converter adds 1440 to x and y (docs/R300.md) */
#define R300_SC_OFS       1440

/* PM4 packets (R5xx Acceleration guide, 6.1) */
#define PKT0(reg, n)  ((uint32_t)(((n) - 1) << 16) | ((reg) >> 2))
#define PKT3(op, n)   ((uint32_t)(0xC0000000u | (((n) - 1) << 16) | ((op) << 8)))
#define PKT3_3D_DRAW_IMMD 0x35

static uint32_t fbits(float f) { union { float f; uint32_t u; } x; x.f = f; return x.u; }

/* --------------------------------------------------------------------------
 * Command buffer
 * -------------------------------------------------------------------------- */

typedef struct {
    uint32_t *buf;
    int       n, cap, ok;
} CmdBuf;

static void cb_need(CmdBuf *c, int more)
{
    if (!c->ok || c->n + more <= c->cap) return;
    int ncap = c->cap ? c->cap * 2 : 1024;
    while (ncap < c->n + more) ncap *= 2;
    uint32_t *nb = (uint32_t *)r9200_realloc(c->buf, (size_t)c->cap * 4, (size_t)ncap * 4);
    if (!nb) { c->ok = 0; return; }
    c->buf = nb;
    c->cap = ncap;
}

static void R(CmdBuf *c, uint32_t reg, uint32_t val)
{
    cb_need(c, 2);
    if (!c->ok) return;
    c->buf[c->n++] = PKT0(reg, 1);
    c->buf[c->n++] = val;
}

/* --------------------------------------------------------------------------
 * Global setup
 * -------------------------------------------------------------------------- */

int r9200_r300_global_init(void)
{
    if (r9200_force_sw || !r9200_r300_enable) return 0;
    if (r9200_chip->family != R9200_FAMILY_R300) return 0;
    s_res = (struct RadeonCPRes *)IExec->OpenResource(RADEONCPRESNAME);
    if (!s_res) {
        R9200_LOG(1, "R300: radeoncp.resource not found; using the CPU rasterizer");
        return 0;
    }
    s_dev = s_res->open(NULL);
    if (!s_dev) {
        R9200_LOG(1, "R300: radeoncp open failed; using the CPU rasterizer");
        s_res = NULL;
        return 0;
    }
    /* GB_TILE_CONFIG below is the RV350 value (one pipe): don't touch other
       chips until they have been tried */
    int chip = s_res->getchip(s_dev);
    if (chip != RADEON_CHIP_RV350) {
        R9200_LOG(1, "R300: radeoncp chip %ld is not an RV350; using the CPU rasterizer", (long)chip);
        s_res->close(s_dev);
        s_dev = NULL;
        s_res = NULL;
        return 0;
    }
    R9200_LOG(1, "R300: native backend on (radeoncp.resource v%lu)", (unsigned long)s_res->Version);
    return 1;
}

int r9200_r300_available(void)
{
    return s_dev != NULL && !r9200_force_sw;
}

void r9200_r300_global_shutdown(void)
{
    if (s_dev && s_res) s_res->close(s_dev);
    s_dev = NULL;
    s_res = NULL;
}

/* R5xx guide 10.4.1, resetting the 3D pipe: idle, GB_TILE_CONFIG (tiling on,
   one pipe, 16-pixel tiles), idle, GA_SOFT_RESET, wait over 1 ms, idle.
   Without it nothing is drawn after a power-on. Done once, from the first
   drawable (a process, so it may Delay). */
static void r300_pipe_reset(void)
{
    if (s_reset_done) return;
    s_res->lock(s_dev);
    s_res->wait_idle(s_dev);
    RADEON_DEV_WRITE(s_dev, 0x4018, 0x11);   /* GB_TILE_CONFIG */
    s_res->wait_idle(s_dev);
    RADEON_DEV_WRITE(s_dev, 0x429c, 0x200);  /* GA_SOFT_RESET */
    if (IDOS) IDOS->Delay(2);
    else for (volatile int i = 0; i < 200000; i++) ;
    s_res->wait_idle(s_dev);
    s_res->unlock(s_dev);
    s_reset_done = 1;
}

static void r300_submit(CmdBuf *c)
{
    s_res->lock(s_dev);
    /* one packet at most 16K dwords: the caller keeps packets small; send
       the buffer in pieces on packet boundaries anyway */
    int pos = 0;
    while (pos < c->n) {
        int end = pos;
        while (end < c->n && end - pos < 8192) {
            uint32_t h = c->buf[end];
            int len = (h >> 30) == 2 ? 1 : (int)(((h >> 16) & 0x3fff) + 2);
            if (end > pos && end - pos + len > 8192) break;
            end += len;
        }
        if (end > c->n) end = c->n;
        s_res->submit(s_dev, c->buf + pos, (uint32)(end - pos));
        pos = end;
    }
    if (s_res->Version >= 2 && s_res->flush) s_res->flush(s_dev);
    s_res->wait_idle(s_dev);
    s_res->unlock(s_dev);
}

/* --------------------------------------------------------------------------
 * Drawable
 * -------------------------------------------------------------------------- */

static struct BitMap *friend_bitmap(MesaDrawable d)
{
    if (d->is_bitmap && d->user_bitmap) return d->user_bitmap;
    if (d->window && d->window->WScreen) return d->window->WScreen->RastPort.BitMap;
    return NULL;
}

/* Lock the bitmap; base, bytes per row and the GPU address of its first
   byte. The GPU sees VRAM at framebuffer_physical. */
static APTR r300_lock(MesaDrawable d, uint8_t **base, uint32_t *bpr, uint32_t *gpu)
{
    APTR b = NULL;
    uint32 pitch = 0;
    APTR lock = IGraphics->LockBitMapTags(d->hw_bitmap, LBM_BaseAddress, &b,
                                          LBM_BytesPerRow, &pitch, TAG_DONE);
    if (!lock) return NULL;
    uint32_t fb = (uint32_t)s_dev->framebuffer;
    uint32_t off = (uint32_t)b - fb;
    if ((uint32_t)b < fb || off >= 0x10000000u || (off & 31) || (pitch & 63)) {
        IGraphics->UnlockBitMap(lock);
        return NULL;
    }
    *base = (uint8_t *)b;
    *bpr = pitch;
    *gpu = (uint32_t)s_dev->framebuffer_physical + off;
    return lock;
}

static int r300_probe_byte_order(MesaDrawable d, uint8_t *base, uint32_t gpu);

int r9200_r300_drawable_init(MesaDrawable d)
{
    if (!d || !s_dev || !IGraphics || r9200_force_sw) return 0;
    struct BitMap *fbm = friend_bitmap(d);
    if (!fbm) return 0;

    uint32 depth = IGraphics->GetBitMapAttr(fbm, BMA_DEPTH);
    uint32 pixf = IGraphics->GetBitMapAttr(fbm, BMA_PIXELFORMAT);
    int bpp;
    if (depth == 16 && (pixf == PIXF_R5G6B5 || pixf == PIXF_R5G6B5PC)) bpp = 2;
    else if (depth == 32 && (pixf == PIXF_A8R8G8B8 || pixf == PIXF_B8G8R8A8)) bpp = 4;
    else {
        R9200_LOG(1, "R300: screen depth %lu / pixel format %lu not handled; using the CPU rasterizer",
                  (unsigned long)depth, (unsigned long)pixf);
        return 0;
    }

    r300_pipe_reset();

    /* rows for the Z buffer and the heap (each 2K aligned), within a
       4096-row bitmap */
    uint32_t est_bpr = ((uint32_t)d->width * (uint32_t)bpp + 63) & ~63u;
    uint32_t zpitch = ((uint32_t)d->width + 15) & ~15u;
    uint32_t zbytes = zpitch * 2 * (uint32_t)d->height;
    uint32_t zrows = (zbytes + 2048) / est_bpr + 1;
    uint32_t heap_rows = (R300_HEAP_BYTES + 2048) / est_bpr + 1;
    if ((uint32_t)d->height + zrows > 4096) zrows = 0;
    if ((uint32_t)d->height + zrows + heap_rows > 4096)
        heap_rows = 4096 - (uint32_t)d->height - zrows;
    heap_rows += zrows;                      /* allocated together */

    d->hw_bitmap = IGraphics->AllocBitMap((uint32)d->width, (uint32)d->height + heap_rows, depth,
                                          BMF_DISPLAYABLE | BMF_MINPLANES | BMF_CLEAR, fbm);
    if (!d->hw_bitmap) {
        R9200_LOG(1, "R300: AllocBitMap %ldx%ld failed; using the CPU rasterizer",
                  (long)d->width, (long)(d->height + heap_rows));
        return 0;
    }

    uint8_t *base; uint32_t bpr, gpu;
    APTR lock = r300_lock(d, &base, &bpr, &gpu);
    if (!lock) {
        R9200_LOG(1, "R300: bitmap not in VRAM (or not aligned); using the CPU rasterizer");
        IGraphics->FreeBitMap(d->hw_bitmap);
        d->hw_bitmap = NULL;
        return 0;
    }
    uint32_t total = ((uint32_t)d->height + heap_rows) * bpr;
    uint32_t zoff = (((gpu + (uint32_t)d->height * bpr) + 2047) & ~2047u) - gpu;
    uint32_t hoff = zoff;
    d->r300_z_ok = 0;
    if (zrows && zoff + zbytes <= total) {
        d->r300_z_off = zoff;
        d->r300_z_pitch = zpitch;
        d->r300_z_ok = 1;
        hoff = (((gpu + zoff + zbytes) + 2047) & ~2047u) - gpu;
    }
    d->r300_z_gpu_valid = 0;                 /* the CPU's depth buffer is current */
    d->r300_z_cpu_valid = 1;
    d->r300_bpp = bpp;
    d->r300_heap_off = hoff;
    d->r300_heap_size = total > hoff + 4096 ? total - hoff : 0;
    d->r300_heap_used = 0;
    d->r300_heap_gen = s_heap_gen++;
    d->r300_tex_ok = d->r300_heap_size ? r300_probe_byte_order(d, base, gpu) : 0;
    if (!d->r300_tex_ok) d->r300_z_ok = 0;   /* its copies need the byte order */
    IGraphics->UnlockBitMap(lock);

    d->r300_active = 1;
    d->hw_dirty = 0;
    R9200_LOG(1, "R300: drawable %ldx%ld, %ld-bit, texture heap %lu KB%s%s",
              (long)d->width, (long)d->height, (long)(bpp * 8),
              (unsigned long)(d->r300_heap_size >> 10),
              d->r300_tex_ok ? "" : " (textures on the CPU)",
              d->r300_z_ok ? ", Z buffer" : " (depth on the CPU)");
    return 1;
}

void r9200_r300_drawable_destroy(MesaDrawable d)
{
    if (!d || !d->r300_active) return;
    if (d->hw_bitmap && IGraphics) IGraphics->FreeBitMap(d->hw_bitmap);
    d->hw_bitmap = NULL;
    d->r300_active = 0;
}

void r9200_r300_drawable_resize(MesaDrawable d)
{
    if (!d || !s_dev || r9200_force_sw) return;
    r9200_r300_drawable_destroy(d);
    r9200_r300_drawable_init(d);
}

void r9200_r300_sync_from_cpu(MesaDrawable d)
{
    struct RastPort rp;
    if (!d || !d->r300_active || !d->cpu_color || !d->cpu_dirty) return;
    IGraphics->InitRastPort(&rp);
    rp.BitMap = d->hw_bitmap;
    IGraphics->WritePixelArray(d->cpu_color, 0, 0, (uint32)(d->width * 4), PIXF_R8G8B8A8,
                               &rp, 0, 0, (uint32)d->width, (uint32)d->height);
    d->cpu_dirty = 0;
}

static void r300_z_download(MesaDrawable d, uint8_t *base);

void r9200_r300_sync_to_cpu(MesaDrawable d)
{
    struct RastPort rp;
    if (!d || !d->r300_active || !d->cpu_color) return;
    /* every draw waited for the GPU to go idle */
    if (d->hw_dirty) {
        IGraphics->InitRastPort(&rp);
        rp.BitMap = d->hw_bitmap;
        IGraphics->ReadPixelArray(&rp, 0, 0, d->cpu_color, 0, 0, (uint32)(d->width * 4),
                                  PIXF_R8G8B8A8, (uint32)d->width, (uint32)d->height);
        d->hw_dirty = 0;
    }
    if (!d->r300_z_cpu_valid && d->cpu_depth) {
        uint8_t *base; uint32_t bpr, gpu;
        APTR lock = r300_lock(d, &base, &bpr, &gpu);
        if (lock) {
            r300_z_download(d, base);
            IGraphics->UnlockBitMap(lock);
        }
        d->r300_z_cpu_valid = 1;
    }
}

int r9200_r300_present(MesaDrawable d)
{
    if (!d || !d->r300_active || !d->hw_bitmap) return 0;
    if (d->cpu_dirty) r9200_r300_sync_from_cpu(d);
    if (!d->is_bitmap && d->window && d->window->RPort) {
        struct Window *win = d->window;
        int ox = (win->Flags & WFLG_GIMMEZEROZERO) ? 0 : win->BorderLeft;
        int oy = (win->Flags & WFLG_GIMMEZEROZERO) ? 0 : win->BorderTop;
        IGraphics->BltBitMapRastPort(d->hw_bitmap, 0, 0, win->RPort, (WORD)ox, (WORD)oy,
                                     (WORD)d->width, (WORD)d->height, 0xC0);
        return 1;
    }
    if (d->is_bitmap && d->user_bitmap) {
        IGraphics->BltBitMap(d->hw_bitmap, 0, 0, d->user_bitmap, 0, 0,
                             d->width, d->height, 0xC0, 0xFF, NULL);
        return 1;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * Textures
 * -------------------------------------------------------------------------- */

/* Make sure the texture is in this drawable's heap; its GPU address and
   pitch in texels. 0 if it does not fit or is not supported. */
static int r300_prepare_tex(MesaDrawable d, R9200Texture *tex, uint8_t *base, uint32_t gpu,
                            uint32_t *tgpu, uint32_t *tpitch)
{
    if (!d->r300_tex_ok || !tex || !tex->rgba || tex->width <= 0 || tex->height <= 0) return 0;
    if (tex->width > R300_MAX_TEX || tex->height > R300_MAX_TEX) return 0;
    uint32_t pitch = ((uint32_t)tex->width + 15) & ~15u;        /* 64-byte rows */
    uint32_t bytes = (pitch * (uint32_t)tex->height * 4 + 2047) & ~2047u;
    if (bytes > d->r300_heap_size) return 0;

    int resident = tex->r300_owner == (void *)d && tex->r300_gen == d->r300_heap_gen &&
                   !tex->w3d_dirty && tex->r300_pitch == pitch;
    if (!resident) {
        if (tex->r300_owner == (void *)d && tex->r300_gen == d->r300_heap_gen &&
            tex->r300_pitch == pitch) {
            /* same place, new contents */
        } else {
            if (d->r300_heap_used + bytes > d->r300_heap_size) {
                /* full: start over; textures from before upload again */
                d->r300_heap_gen = s_heap_gen++;
                d->r300_heap_used = 0;
            }
            tex->r300_off = d->r300_heap_off + d->r300_heap_used;
            d->r300_heap_used += bytes;
            tex->r300_owner = (void *)d;
            tex->r300_gen = d->r300_heap_gen;
            tex->r300_pitch = pitch;
        }
        /* rows as R,G,B,A bytes; the byte order is undone by the texture
           unit's swizzle (r300_probe_byte_order) */
        for (int y = 0; y < tex->height; y++) {
            uint32_t *dst = (uint32_t *)(base + tex->r300_off + (uint32_t)y * pitch * 4);
            const uint32_t *src = (const uint32_t *)(tex->rgba + (size_t)y * (size_t)tex->width * 4);
            for (int x = 0; x < tex->width; x++) dst[x] = src[x];
        }
        tex->w3d_dirty = 0;
    }
    *tgpu = gpu + tex->r300_off;
    *tpitch = pitch;
    return 1;
}

static uint32_t tx_clamp(GLenum w)
{
    switch (w) {
        case GL_REPEAT:          return 0;
        case GL_MIRRORED_REPEAT: return 1;
        default:                 return 2;   /* clamp to the last texel */
    }
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

static int gl_blend_factor(GLenum f, uint32_t *out)
{
    switch (f) {
        case GL_ZERO:                *out = 32; return 1;
        case GL_ONE:                 *out = 33; return 1;
        case GL_SRC_COLOR:           *out = 34; return 1;
        case GL_ONE_MINUS_SRC_COLOR: *out = 35; return 1;
        case GL_DST_COLOR:           *out = 36; return 1;
        case GL_ONE_MINUS_DST_COLOR: *out = 37; return 1;
        case GL_SRC_ALPHA:           *out = 38; return 1;
        case GL_ONE_MINUS_SRC_ALPHA: *out = 39; return 1;
        case GL_DST_ALPHA:           *out = 40; return 1;
        case GL_ONE_MINUS_DST_ALPHA: *out = 41; return 1;
        case GL_SRC_ALPHA_SATURATE:  *out = 42; return 1;
        default:                     return 0;   /* constant colour: CPU */
    }
}

static int gl_blend_eq(GLenum e, uint32_t *out)
{
    switch (e) {
        case GL_FUNC_ADD:              *out = 0; return 1;
        case GL_FUNC_SUBTRACT:         *out = 2; return 1;
        case GL_FUNC_REVERSE_SUBTRACT: *out = 6; return 1;
        case GL_MIN:                   *out = 4; return 1;
        case GL_MAX:                   *out = 5; return 1;
        default:                       return 0;
    }
}

/* The state that does not change between draws (docs/R300.md). */
static void emit_fixed_state(CmdBuf *c)
{
    R(c, 0x4f00, 0);                         /* ZB_CNTL: no Z, no stencil */
    R(c, 0x4f04, 0);                         /* ZB_ZSTENCILCNTL */
    R(c, 0x4bc0, 0);                         /* FG_FOG_BLEND */
    R(c, 0x4bd4, 0);                         /* FG_ALPHA_FUNC */
    R(c, 0x4e00, 0);                         /* RB3D_CCTL */
    R(c, 0x4e08, 0);                         /* RB3D_ABLENDCNTL */
    R(c, 0x4e18, 0);                         /* RB3D_ROPCNTL */
    R(c, 0x4e50, 0);                         /* RB3D_DITHER_CTL */
    R(c, 0x4008, 0);                         /* GB_ENABLE */
    /* samples at the pixel centre: after a power-on they sit on the corner
       and pixels on edges and the diagonal go missing */
    R(c, 0x4010, 0x66666666);                /* GB_MSPOS0 */
    R(c, 0x4014, 0x06666666);                /* GB_MSPOS1 */
    R(c, 0x4020, 0);                         /* GB_AA_CONFIG */
    R(c, 0x401c, 0);                         /* GB_SELECT: W from 1/W (perspective) */
    R(c, 0x4278, 0x3000a);                   /* GA_COLOR_CONTROL: gouraud, provoking last */
    R(c, 0x4288, 0);                         /* GA_POLY_MODE */
    R(c, 0x428c, 0x5);                       /* GA_ROUND_MODE */
    R(c, 0x4290, 0);                         /* GA_OFFSET */
    R(c, 0x42b8, 0);                         /* SU_CULL_MODE: none (culled on the CPU) */
    R(c, 0x43a8, 5);                         /* SC_EDGERULE: like GL's top-left rule */
    R(c, 0x43d0, 0xffff);                    /* SC_CLIP_RULE */
    R(c, 0x43e8, 0xffffff);                  /* SC_SCREENDOOR */
    R(c, 0x43a4, 0);                         /* SC_HYPERZ_EN */
    R(c, 0x2140, 1u << 8);                   /* VAP_CNTL_STATUS: PVS bypass */
    /* vertices are clip coordinates: identity viewport, divide by W */
    R(c, 0x20b0, 0x3fu | (1u << 10));        /* VAP_VTE_CNTL */
    R(c, 0x2098, fbits(1.0f));               /* VAP_VPORT_XSCALE */
    R(c, 0x209c, 0);                         /* VAP_VPORT_XOFFSET */
    R(c, 0x20a0, fbits(1.0f));               /* VAP_VPORT_YSCALE */
    R(c, 0x20a4, 0);                         /* VAP_VPORT_YOFFSET */
    R(c, 0x20a8, fbits(1.0f));               /* VAP_VPORT_ZSCALE */
    R(c, 0x20ac, 0);                         /* VAP_VPORT_ZOFFSET */
    R(c, 0x221c, 1u << 16);                  /* VAP_CLIP_CNTL: no clipping (scissor does it) */
    R(c, 0x21dc, 0);                         /* VAP_PSC_SGN_NORM_CNTL */
    R(c, 0x46b4, 0);                         /* US_W_FMT */
}

typedef struct {
    int      use_tex;
    uint32_t tgpu, tpitch, tw, th, tfilter;
    int      blend_on;
    uint32_t blendcntl;
    uint32_t chmask;
    int      sx0, sy0, sx1, sy1;             /* scissor, inclusive, target pixels */
    int      ztest, zwrite;
    uint32_t zfunc, zgpu, zpitch;
} DrawState;

static void emit_draw_state(CmdBuf *c, MesaDrawable d, uint32_t cgpu, uint32_t cpitch, uint32_t cfmt,
                            const DrawState *s)
{
    R(c, 0x4e4c, 0xa);                       /* RB3D_DSTCACHE_CTLSTAT: flush + free */
    emit_fixed_state(c);
    R(c, 0x4e28, cgpu);                      /* RB3D_COLOROFFSET0 */
    R(c, 0x4e38, cpitch | (cfmt << 21));     /* RB3D_COLORPITCH0: pitch in pixels, RGB565 (4) or ARGB8888 (6) */
    R(c, 0x4e04, s->blend_on ? s->blendcntl : 0); /* RB3D_BLENDCNTL */
    R(c, 0x4e0c, s->chmask);                 /* RB3D_COLOR_CHANNEL_MASK */
    uint32_t smin = (uint32_t)(s->sx0 + R300_SC_OFS) | ((uint32_t)(s->sy0 + R300_SC_OFS) << 13);
    uint32_t smax = (uint32_t)(s->sx1 + R300_SC_OFS) | ((uint32_t)(s->sy1 + R300_SC_OFS) << 13);
    R(c, 0x43e0, smin);                      /* SC_SCISSOR0 */
    R(c, 0x43e4, smax);                      /* SC_SCISSOR1 */
    uint32_t cmin = R300_SC_OFS | (R300_SC_OFS << 13);
    uint32_t cmax = (uint32_t)(d->width - 1 + R300_SC_OFS) | ((uint32_t)(d->height - 1 + R300_SC_OFS) << 13);
    R(c, 0x43b0, cmin);                      /* SC_CLIP_0_A */
    R(c, 0x43b4, cmax);                      /* SC_CLIP_0_B */
    if (s->ztest) {
        /* 16-bit integer Z, linear, no hierarchical Z or compression; depth
           from the scan converter. SU_DEPTH_SCALE 2^24 - 1: depth becomes
           24-bit fixed point, of which the 16-bit format keeps the top bits */
        R(c, 0x4f18, 0x3);                   /* ZB_ZCACHE_CTLSTAT: flush + free */
        R(c, 0x4f10, 0);                     /* ZB_FORMAT: 16-bit integer Z */
        R(c, 0x4f14, 0);                     /* ZB_ZTOP */
        R(c, 0x4f1c, 0);                     /* ZB_BW_CNTL */
        R(c, 0x4f20, s->zgpu);               /* ZB_DEPTHOFFSET */
        R(c, 0x4f24, s->zpitch);             /* ZB_DEPTHPITCH: linear, no swap */
        R(c, 0x4f60, 0);                     /* ZB_DEPTHXY_OFFSET */
        R(c, 0x4f08, 0);                     /* ZB_STENCILREFMASK */
        R(c, 0x4bd8, 0);                     /* FG_DEPTH_SRC */
        R(c, 0x42c0, fbits(16777215.0f));    /* SU_DEPTH_SCALE */
        R(c, 0x42c4, 0);                     /* SU_DEPTH_OFFSET */
        R(c, 0x4f04, s->zfunc);              /* ZB_ZSTENCILCNTL: ZFUNC */
        R(c, 0x4f00, 2u | (s->zwrite ? 4u : 0)); /* ZB_CNTL: Z test (and writes) */
    }
    if (s->use_tex) {
        /* rasterizer: colour to pixel register 0, texture coordinate to 1 */
        R(c, 0x4300, 4u | (1u << 7));        /* RS_COUNT */
        R(c, 0x4304, 0);                     /* RS_INST_COUNT */
        R(c, 0x4310, (0u << 13) | (1u << 16) | (2u << 19) | (3u << 22)); /* RS_IP_0 */
        R(c, 0x4330, (1u << 3) | (1u << 6) | (1u << 14)); /* RS_INST_0 */
        R(c, 0x4100, 0);                     /* TX_INVALTAGS */
        R(c, 0x4400, s->tfilter);            /* TX_FILTER0_0 */
        R(c, 0x4440, 0);                     /* TX_FILTER1_0 */
        R(c, 0x4480, (s->tw - 1) | ((s->th - 1) << 11) | (1u << 31)); /* TX_FORMAT0_0: one level, TXPITCH */
        /* TX_FMT_8_8_8_8 with the swizzle that undoes the CPU's byte order:
           the CPU wrote R,G,B,A to bytes 0..3 */
        const uint8_t *p = d->r300_perm;
        R(c, 0x44c0, 12u | ((uint32_t)p[3] << 9) | ((uint32_t)p[0] << 12) |
                     ((uint32_t)p[1] << 15) | ((uint32_t)p[2] << 18)); /* TX_FORMAT1_0 */
        R(c, 0x4500, s->tpitch - 1);         /* TX_FORMAT2_0 */
        R(c, 0x4540, s->tgpu);               /* TX_OFFSET_0 */
        R(c, 0x4104, 1);                     /* TX_ENABLE: map 0 */
        /* t = LD(r1); out = r0 * t */
        R(c, 0x4600, 1u << 3);               /* US_CONFIG */
        R(c, 0x4604, 1);                     /* US_PIXSIZE */
        R(c, 0x4608, (1u << 6) | (1u << 18)); /* US_CODE_OFFSET */
        R(c, 0x461c, 1u << 22);              /* US_CODE_ADDR_3 */
        R(c, 0x4620, 1u | (1u << 6) | (0u << 11) | (1u << 15)); /* US_TEX_INST_0 */
        R(c, 0x46c0, 0u | (1u << 6) | (7u << 26)); /* US_ALU_RGB_ADDR_0 */
        R(c, 0x48c0, 0u | (4u << 7) | (20u << 14) | (1u << 30)); /* US_ALU_RGB_INST_0 */
        R(c, 0x47c0, 0u | (1u << 6) | (1u << 24)); /* US_ALU_ALPHA_ADDR_0 */
        R(c, 0x49c0, 9u | (10u << 7) | (16u << 14) | (1u << 30)); /* US_ALU_ALPHA_INST_0 */
    } else {
        R(c, 0x4300, 1u << 7);               /* RS_COUNT: one colour */
        R(c, 0x4304, 0);                     /* RS_INST_COUNT */
        R(c, 0x4310, (4u << 13) | (4u << 16) | (4u << 19) | (5u << 22)); /* RS_IP_0 */
        R(c, 0x4330, 1u << 14);              /* RS_INST_0 */
        R(c, 0x4104, 0);                     /* TX_ENABLE: none */
        R(c, 0x4600, 0);                     /* US_CONFIG */
        R(c, 0x4604, 0);                     /* US_PIXSIZE */
        R(c, 0x4608, 1u << 6);               /* US_CODE_OFFSET */
        R(c, 0x461c, 1u << 22);              /* US_CODE_ADDR_3 */
        R(c, 0x46c0, 7u << 26);              /* US_ALU_RGB_ADDR_0 */
        R(c, 0x48c0, 0u | (21u << 7) | (20u << 14) | (1u << 30)); /* MAD r0.rgb, 1, 0 */
        R(c, 0x47c0, 1u << 24);              /* US_ALU_ALPHA_ADDR_0 */
        R(c, 0x49c0, 9u | (17u << 7) | (16u << 14) | (1u << 30)); /* MAD r0.a, 1, 0 */
    }
    /* US_OUT_FMT_0: C4_8; the CB takes C0..C3 as B, G, R, A */
    R(c, 0x46a4, (3u << 8) | (2u << 10) | (1u << 12) | (0u << 14));
    /* vertex format: xyzw, rgba (, strq) */
    R(c, 0x2090, 0x3);                       /* VAP_OUT_VTX_FMT_0: position, colour 0 */
    R(c, 0x2094, s->use_tex ? 4 : 0);        /* VAP_OUT_VTX_FMT_1: texture 0, 4 components */
    R(c, 0x20b4, s->use_tex ? 12u : 8u);     /* VAP_VTX_SIZE */
    /* in the bypass colour 0 is input vector 2 and texture 0 is vector 6 */
    R(c, 0x2150, 3u | (3u << 16) | (2u << 24) | (s->use_tex ? 0 : 1u << 29)); /* VAP_PROG_STREAM_CNTL_0 */
    R(c, 0x21e0, 0xf688f688);                /* VAP_PROG_STREAM_CNTL_EXT_0 */
    if (s->use_tex) {
        R(c, 0x2154, 3u | (6u << 8) | (1u << 13)); /* VAP_PROG_STREAM_CNTL_1 */
        R(c, 0x21e4, 0xf688);                /* VAP_PROG_STREAM_CNTL_EXT_1 */
    }
}

/* How a texel the CPU writes lands in VRAM: draw one ARGB8888 pixel of a
   known colour at the start of the texture heap and read its bytes back.
   The GPU stores the dword A,R,G,B little-endian: VRAM bytes B,G,R,A. CPU
   byte i then holds VRAM byte perm[i], which is the texture component the
   CPU's byte i becomes. 0 if the pixel does not show up as expected. */
static int r300_probe_byte_order(MesaDrawable d, uint8_t *base, uint32_t gpu)
{
    static const uint8_t vb[4] = { 0x20, 0x60, 0xa0, 0xe0 };  /* VRAM bytes B, G, R, A */
    volatile uint8_t *p = base + d->r300_heap_off;
    for (int i = 0; i < 64; i++) p[i] = 0;
    DrawState s;
    r9200_memset(&s, 0, sizeof(s));
    s.chmask = 0xf;                          /* scissor (0,0)-(0,0) */
    CmdBuf c = { NULL, 0, 0, 1 };
    emit_draw_state(&c, d, gpu + d->r300_heap_off, 16, 6, &s);
    float r = vb[2] / 255.0f, g = vb[1] / 255.0f, b = vb[0] / 255.0f, a = vb[3] / 255.0f;
    static const float qx[6] = { 0, 1, 1, 0, 1, 0 }, qy[6] = { 0, 0, 1, 0, 1, 1 };
    cb_need(&c, 2 + 6 * 8);
    if (c.ok) {
        c.buf[c.n++] = PKT3(PKT3_3D_DRAW_IMMD, 1 + 6 * 8);
        c.buf[c.n++] = 4u | (3u << 4) | (6u << 16);  /* triangle list, 6 vertices */
        for (int k = 0; k < 6; k++) {
            uint32_t v[8] = { fbits(qx[k]), fbits(qy[k]), 0, fbits(1.0f), fbits(r), fbits(g), fbits(b), fbits(a) };
            for (int j = 0; j < 8; j++) c.buf[c.n++] = v[j];
        }
    }
    R(&c, 0x4e4c, 0xa);                      /* flush + free the colour cache */
    if (!c.ok) { r9200_free(c.buf); return 0; }
    r300_submit(&c);
    r9200_free(c.buf);
    int seen = 0;
    for (int i = 0; i < 4; i++) {
        int v = p[i], best = -1, bd = 16;
        for (int k = 0; k < 4; k++) {
            int dd = v > vb[k] ? v - vb[k] : vb[k] - v;
            if (dd < bd) { bd = dd; best = k; }
        }
        if (best < 0 || (seen & (1 << best))) {
            R9200_LOG(1, "R300: test pixel not as expected (%02lx %02lx %02lx %02lx)",
                      (unsigned long)p[0], (unsigned long)p[1], (unsigned long)p[2], (unsigned long)p[3]);
            return 0;
        }
        seen |= 1 << best;
        d->r300_perm[i] = (uint8_t)best;
    }
    R9200_LOG(1, "R300: CPU bytes are texture components %ld %ld %ld %ld",
              (long)d->r300_perm[0], (long)d->r300_perm[1], (long)d->r300_perm[2], (long)d->r300_perm[3]);
    return 1;
}

/* The Z buffer as the CPU sees it: per dword two 16-bit values, z0 in VRAM
   bytes 0-1 and z1 in 2-3 (little-endian), the CPU's byte i being VRAM
   byte perm[i]. */
static void r300_z_download(MesaDrawable d, uint8_t *base)
{
    const uint8_t *p = d->r300_perm;
    for (int y = 0; y < d->height; y++) {
        const volatile uint32_t *row = (const volatile uint32_t *)(base + d->r300_z_off +
                                                                   (uint32_t)y * d->r300_z_pitch * 2);
        float *dst = d->cpu_depth + (size_t)y * (size_t)d->width;
        for (int x = 0; x < d->width; x += 2) {
            uint32_t v = row[x >> 1];
            uint8_t vb[4];
            for (int i = 0; i < 4; i++) vb[p[i]] = (uint8_t)(v >> (24 - 8 * i));
            dst[x] = (float)(vb[0] | (vb[1] << 8)) * (1.0f / 65535.0f);
            if (x + 1 < d->width) dst[x + 1] = (float)(vb[2] | (vb[3] << 8)) * (1.0f / 65535.0f);
        }
    }
}

static void r300_z_upload(MesaDrawable d, uint8_t *base)
{
    const uint8_t *p = d->r300_perm;
    for (int y = 0; y < d->height; y++) {
        volatile uint32_t *row = (volatile uint32_t *)(base + d->r300_z_off + (uint32_t)y * d->r300_z_pitch * 2);
        const float *src = d->cpu_depth + (size_t)y * (size_t)d->width;
        for (int x = 0; x < d->width; x += 2) {
            uint32_t z0 = (uint32_t)(r9200_clampf(src[x], 0.0f, 1.0f) * 65535.0f + 0.5f);
            uint32_t z1 = x + 1 < d->width ? (uint32_t)(r9200_clampf(src[x + 1], 0.0f, 1.0f) * 65535.0f + 0.5f) : 0xffff;
            uint8_t vb[4] = { (uint8_t)z0, (uint8_t)(z0 >> 8), (uint8_t)z1, (uint8_t)(z1 >> 8) };
            uint32_t v = 0;
            for (int i = 0; i < 4; i++) v |= (uint32_t)vb[p[i]] << (24 - 8 * i);
            row[x >> 1] = v;
        }
    }
}

static uint32_t gl_zfunc(GLenum f)
{
    switch (f) {
        case GL_NEVER:    return 0;
        case GL_LESS:     return 1;
        case GL_LEQUAL:   return 2;
        case GL_EQUAL:    return 3;
        case GL_GEQUAL:   return 4;
        case GL_GREATER:  return 5;
        case GL_NOTEQUAL: return 6;
        default:          return 7;  /* GL_ALWAYS */
    }
}

/* Is the vertex somewhere the setup unit handles (with the 1440 offset,
   x and y must stay inside 0..8191 after it)? */
static int vert_ok(const R9200DrawVert *v)
{
    return v->inv_w > 1e-6f && v->x > -1400.0f && v->x < 6000.0f &&
           v->y > -1400.0f && v->y < 6000.0f;
}

/* is_clear: 1 a colour clear, 2 a depth clear (colour kept), 3 both */
static int r300_draw(MesaContext ctx, MesaDrawable d, R9200Texture *tex, R9200Sampler *samp,
                     const R9200DrawVert *verts, int num_verts,
                     const uint32_t *idx, int num_idx, int use_tex, int is_clear)
{
    DrawState s;
    r9200_memset(&s, 0, sizeof(s));

    if (!is_clear) {
        if (ctx->stencil_test || ctx->ff_alpha_test) return 0;
        if (ctx->depth_test) {
            if (!d->r300_z_ok || ctx->polygon_offset_fill || !d->cpu_depth) return 0;
            s.ztest = 1;
            s.zfunc = gl_zfunc(ctx->depth_func);
            s.zwrite = ctx->depth_mask ? 1 : 0;
        }
        if (ctx->blend_enabled) {
            uint32_t sf, df, eq;
            if (!gl_blend_factor(ctx->blend_src_rgb, &sf) || !gl_blend_factor(ctx->blend_dst_rgb, &df) ||
                !gl_blend_eq(ctx->blend_eq_rgb, &eq))
                return 0;
            s.blend_on = 1;
            s.blendcntl = 1u | (1u << 2) | (eq << 12) | (sf << 16) | (df << 24);
        }
        for (int i = 0; i < num_verts; i++)
            if (!vert_ok(&verts[i])) return 0;
    }
    s.chmask = (ctx->color_mask[2] ? 1u : 0) | (ctx->color_mask[1] ? 2u : 0) |
               (ctx->color_mask[0] ? 4u : 0) | (ctx->color_mask[3] ? 8u : 0);
    if (is_clear & 2) {
        /* depth clear: Z always passes and is written */
        s.ztest = 1;
        s.zfunc = 7;
        s.zwrite = 1;
    }
    if (!s.chmask || !(is_clear & 1 || !is_clear)) {
        /* no colour to write: keep it by blending with ZERO, ONE */
        if (!s.ztest || !s.zwrite) return 1;
        s.chmask = 0xf;
        s.blend_on = 1;
        s.blendcntl = 1u | (1u << 2) | (32u << 16) | (33u << 24);
    }

    if (use_tex && tex) {
        if (tex->width > R300_MAX_TEX || tex->height > R300_MAX_TEX || !d->r300_tex_ok) return 0;
        GLenum ws = samp ? samp->wrap_s : tex->wrap_s, wt = samp ? samp->wrap_t : tex->wrap_t;
        int pot = !(tex->width & (tex->width - 1)) && !(tex->height & (tex->height - 1));
        if (!pot && (ws != GL_CLAMP_TO_EDGE || wt != GL_CLAMP_TO_EDGE)) return 0;
        GLenum minf = samp ? samp->min_filter : tex->min_filter;
        GLenum magf = samp ? samp->mag_filter : tex->mag_filter;
        uint32_t fmin = (minf == GL_NEAREST || minf == GL_NEAREST_MIPMAP_NEAREST ||
                         minf == GL_NEAREST_MIPMAP_LINEAR) ? 1u : 2u;
        uint32_t fmag = magf == GL_NEAREST ? 1u : 2u;
        s.use_tex = 1;
        s.tw = (uint32_t)tex->width;
        s.th = (uint32_t)tex->height;
        s.tfilter = tx_clamp(ws) | (tx_clamp(wt) << 3) | (2u << 6) | (fmag << 9) | (fmin << 11);
    }

    /* scissor in target pixels (y down), inclusive */
    s.sx0 = 0; s.sy0 = 0; s.sx1 = d->width - 1; s.sy1 = d->height - 1;
    if (ctx->scissor_enabled) {
        int x0 = ctx->scissor_x, x1 = ctx->scissor_x + ctx->scissor_w - 1;
        int y0 = d->height - (ctx->scissor_y + ctx->scissor_h), y1 = d->height - 1 - ctx->scissor_y;
        if (x0 > s.sx0) s.sx0 = x0;
        if (y0 > s.sy0) s.sy0 = y0;
        if (x1 < s.sx1) s.sx1 = x1;
        if (y1 < s.sy1) s.sy1 = y1;
        if (s.sx0 > s.sx1 || s.sy0 > s.sy1) return 1;
    }

    if (d->cpu_dirty) r9200_r300_sync_from_cpu(d);

    uint8_t *base; uint32_t bpr, gpu;
    APTR lock = r300_lock(d, &base, &bpr, &gpu);
    if (!lock) return 0;
    if (s.use_tex && !r300_prepare_tex(d, tex, base, gpu, &s.tgpu, &s.tpitch)) {
        IGraphics->UnlockBitMap(lock);
        return 0;
    }
    if (s.ztest) {
        s.zgpu = gpu + d->r300_z_off;
        s.zpitch = d->r300_z_pitch;
        /* a depth clear of the whole buffer needs no copy first */
        int whole = (is_clear & 2) && s.sx0 == 0 && s.sy0 == 0 &&
                    s.sx1 == d->width - 1 && s.sy1 == d->height - 1;
        if (!d->r300_z_gpu_valid && !whole) r300_z_upload(d, base);
        d->r300_z_gpu_valid = 1;
    }

    CmdBuf c = { NULL, 0, 0, 1 };
    emit_draw_state(&c, d, gpu, bpr / (uint32_t)d->r300_bpp, d->r300_bpp == 4 ? 6u : 4u, &s);

    /* triangles, at most 450 a packet (12 floats a vertex: 16201 dwords) */
    const int nf = s.use_tex ? 12 : 8;
    int cull = !is_clear && ctx->cull_face;
    int t = 0, ntri = num_idx / 3;
    while (t < ntri) {
        int start = c.n;
        cb_need(&c, 2 + 450 * 3 * nf);
        if (!c.ok) break;
        c.n += 2;
        int nv = 0;
        for (; t < ntri && nv < 450 * 3; t++) {
            const R9200DrawVert *v[3] = { &verts[idx[t * 3]], &verts[idx[t * 3 + 1]], &verts[idx[t * 3 + 2]] };
            if (cull) {
                /* window y is down: a GL counter-clockwise triangle has a
                   negative area here */
                float area = (v[1]->x - v[0]->x) * (v[2]->y - v[0]->y) - (v[2]->x - v[0]->x) * (v[1]->y - v[0]->y);
                int ccw = area < 0.0f;
                int front = (ctx->front_face == GL_CW) ? !ccw : ccw;
                if (ctx->cull_mode == GL_FRONT_AND_BACK) continue;
                if (ctx->cull_mode == GL_FRONT ? front : !front) continue;
            }
            for (int k = 0; k < 3; k++) {
                float w = 1.0f / v[k]->inv_w;
                uint32_t *o = c.buf + c.n;
                o[0] = fbits(v[k]->x * w);
                o[1] = fbits(v[k]->y * w);
                o[2] = fbits(v[k]->z * w);
                o[3] = fbits(w);
                o[4] = fbits(r9200_clampf(v[k]->r, 0.0f, 1.0f));
                o[5] = fbits(r9200_clampf(v[k]->g, 0.0f, 1.0f));
                o[6] = fbits(r9200_clampf(v[k]->b, 0.0f, 1.0f));
                o[7] = fbits(r9200_clampf(v[k]->a, 0.0f, 1.0f));
                if (nf == 12) {
                    o[8] = fbits(v[k]->u);
                    o[9] = fbits(v[k]->v);
                    o[10] = 0;
                    o[11] = fbits(1.0f);
                }
                c.n += nf;
                nv++;
            }
        }
        if (!nv) { c.n = start; continue; }
        c.buf[start] = PKT3(PKT3_3D_DRAW_IMMD, 1 + nv * nf);
        c.buf[start + 1] = 4u | (3u << 4) | ((uint32_t)nv << 16); /* VAP_VF_CNTL: triangle list, vertex data */
    }
    R(&c, 0x4e4c, 0xa);                      /* flush + free the colour cache */
    if (s.ztest) R(&c, 0x4f18, 0x3);         /* flush + free the Z cache */

    int ok = c.ok;
    if (ok) r300_submit(&c);
    r9200_free(c.buf);
    IGraphics->UnlockBitMap(lock);
    if (!ok) return 0;
    if (s.ztest && s.zwrite) d->r300_z_cpu_valid = 0;
    d->hw_dirty = 1;
    d->cpu_dirty = 0;
    return 1;
}

int r9200_r300_draw_tris(MesaContext ctx, MesaDrawable d, R9200Texture *tex, R9200Sampler *samp,
                         const R9200DrawVert *verts, int num_verts,
                         const uint32_t *indices, int num_indices, int use_tex)
{
    if (!ctx || !d || !d->r300_active || !s_dev) return 0;
    if (num_verts <= 0 || num_indices < 3) return 1;
    return r300_draw(ctx, d, tex, samp, verts, num_verts, indices, num_indices, use_tex, 0);
}

/* glClear: colour and depth by one quad over the scissor rectangle, at the
   clear depth, blending off. What it leaves (stencil, or depth without a
   GPU Z buffer) is returned in *left for the CPU. */
int r9200_r300_clear(MesaContext ctx, MesaDrawable d, GLbitfield mask, GLbitfield *left)
{
    *left = mask & GL_STENCIL_BUFFER_BIT;
    if (!ctx || !d || !d->r300_active || !s_dev) return 0;
    int what = (mask & GL_COLOR_BUFFER_BIT) ? 1 : 0;
    if ((mask & GL_DEPTH_BUFFER_BIT) && ctx->depth_mask) {
        if (d->r300_z_ok && d->cpu_depth) what |= 2;
        else *left |= GL_DEPTH_BUFFER_BIT;
    }
    if (!what) return 1;
    float z = r9200_clampf(ctx->clear_depth, 0.0f, 1.0f);
    float r = r9200_clampf(ctx->clear_r, 0.0f, 1.0f), g = r9200_clampf(ctx->clear_g, 0.0f, 1.0f);
    float b = r9200_clampf(ctx->clear_b, 0.0f, 1.0f), a = r9200_clampf(ctx->clear_a, 0.0f, 1.0f);
    float w = (float)d->width, h = (float)d->height;
    R9200DrawVert q[4] = {
        { 0, 0, z, 1, 0, 0, r, g, b, a }, { w, 0, z, 1, 0, 0, r, g, b, a },
        { w, h, z, 1, 0, 0, r, g, b, a }, { 0, h, z, 1, 0, 0, r, g, b, a },
    };
    static const uint32_t qi[6] = { 0, 1, 2, 0, 2, 3 };
    if (!r300_draw(ctx, d, NULL, NULL, q, 4, qi, 6, 0, what)) {
        *left = mask;
        return 0;
    }
    return 1;
}

#else /* host build: no R300 */

int  r9200_r300_global_init(void) { return 0; }
int  r9200_r300_available(void) { return 0; }
void r9200_r300_global_shutdown(void) {}
int  r9200_r300_drawable_init(MesaDrawable d) { (void)d; return 0; }
void r9200_r300_drawable_destroy(MesaDrawable d) { (void)d; }
void r9200_r300_drawable_resize(MesaDrawable d) { (void)d; }
void r9200_r300_sync_from_cpu(MesaDrawable d) { (void)d; }
void r9200_r300_sync_to_cpu(MesaDrawable d) { (void)d; }
int  r9200_r300_present(MesaDrawable d) { (void)d; return 0; }
int  r9200_r300_draw_tris(MesaContext ctx, MesaDrawable d, R9200Texture *tex, R9200Sampler *samp,
                          const R9200DrawVert *verts, int num_verts,
                          const uint32_t *indices, int num_indices, int use_tex)
{
    (void)ctx; (void)d; (void)tex; (void)samp; (void)verts; (void)num_verts;
    (void)indices; (void)num_indices; (void)use_tex;
    return 0;
}
int  r9200_r300_clear(MesaContext ctx, MesaDrawable d, GLbitfield mask, GLbitfield *left) { (void)ctx; (void)d; *left = mask; return 0; }

#endif /* __amigaos4__ */
