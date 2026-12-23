/* SPDX-License-Identifier: MIT */
/*
 * AmigaOS 4 Warp3D.library V5 hardware backend for ATI Radeon 9200 (RV280/R200).
 *
 * Allocates an offscreen VRAM BitMap per drawable (friend of the screen bitmap),
 * runs hardware-accelerated Warp3D vertex-array draws (W3D_DrawElements), pads
 * NPOT textures to power-of-two with edge clamping for R200 compatibility, and
 * presents to the Intuition window via VRAM-to-VRAM BltBitMapRastPort().
 *
 * Gracefully degrades to the CPU rasterizer if Warp3D.library is absent, busy,
 * or MESA_R9200_SW=1 is set.
 */
#include "r9200_internal.h"
#include "r9200_libc.h"

#ifdef __amigaos4__
#include <exec/exec.h>
#include <graphics/gfx.h>
#include <graphics/modeid.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/warp3d.h>
#include <warp3d/warp3d.h>

extern struct ExecIFace      *IExec;
extern struct GraphicsIFace  *IGraphics;
extern struct IntuitionIFace *IIntuition;

struct Library     *Warp3DBase = NULL;
struct Warp3DIFace *IWarp3D    = NULL;

static int next_pow2(int v)
{
    int p = 1;
    if (v <= 1) return 1;
    while (p < v && p < GL_MAX_TEXTURE_SIZE_R9200) p <<= 1;
    return p;
}

int r9200_w3d_global_init(void)
{
    if (r9200_force_sw) {
        R9200_LOG(1, "Warp3D disabled by MESA_R9200_SW=1");
        return 0;
    }
    if (r9200_chip->family == R9200_FAMILY_R300) {
        /* FE has no Warp3D driver for the 9500-9800 family; W3D_R200 still
           reports 3D hardware, but every context would fail */
        R9200_LOG(1, "no Warp3D driver for the %s (%s); using the CPU rasterizer",
                  r9200_chip->name, r9200_chip->codename);
        return 0;
    }
    Warp3DBase = IExec->OpenLibrary("Warp3D.library", 5);
    if (!Warp3DBase) {
        R9200_LOG(1, "Warp3D.library v5+ not found; using CPU rasterizer");
        return 0;
    }
    IWarp3D = (struct Warp3DIFace *)IExec->GetInterface(Warp3DBase, "main", 1, NULL);
    if (!IWarp3D) {
        IExec->CloseLibrary(Warp3DBase);
        Warp3DBase = NULL;
        return 0;
    }
    uint32 drv = IWarp3D->W3D_CheckDriver();
    if (!(drv & W3D_DRIVER_3DHW)) {
        R9200_LOG(1, "Warp3D reports no 3D hardware (flags=0x%lx); using CPU fallback",
                  (unsigned long)drv);
        IExec->DropInterface((struct Interface *)IWarp3D);
        IExec->CloseLibrary(Warp3DBase);
        IWarp3D = NULL;
        Warp3DBase = NULL;
        return 0;
    }
    R9200_LOG(1, "Warp3D.library v5 initialized (3D HW available, flags=0x%lx)",
              (unsigned long)drv);
    return 1;
}

int r9200_w3d_available(void)
{
    return IWarp3D != NULL && !r9200_force_sw;
}

void r9200_w3d_global_shutdown(void)
{
    if (IWarp3D)    { IExec->DropInterface((struct Interface *)IWarp3D); IWarp3D = NULL; }
    if (Warp3DBase) { IExec->CloseLibrary(Warp3DBase); Warp3DBase = NULL; }
}

static struct BitMap *drawable_friend_bm(MesaDrawable d)
{
    if (!d) return NULL;
    if (d->is_bitmap && d->user_bitmap)
        return d->user_bitmap;
    if (d->window && d->window->WScreen && d->window->WScreen->RastPort.BitMap)
        return d->window->WScreen->RastPort.BitMap;
    return NULL;
}

int r9200_w3d_drawable_init(MesaDrawable d)
{
    struct BitMap *friend_bm;
    uint32 err = 0;
    uint32 mode_id = INVALID_ID;

    if (!d || !IWarp3D || !IGraphics || r9200_force_sw) return 0;

    friend_bm = drawable_friend_bm(d);
    if (!friend_bm) return 0;

    if (!d->is_bitmap && d->window && d->window->WScreen) {
        mode_id = IGraphics->GetVPModeID(&d->window->WScreen->ViewPort);
    } else if (IIntuition) {
        struct Screen *wb = IIntuition->LockPubScreen(NULL);
        if (wb) {
            mode_id = IGraphics->GetVPModeID(&wb->ViewPort);
            IIntuition->UnlockPubScreen(NULL, wb);
        }
    }

    /* No driver for this screen mode: don't allocate a VRAM bitmap that
       W3D_CreateContext would refuse anyway */
    if (mode_id != INVALID_ID && !IWarp3D->W3D_TestMode(mode_id)) {
        R9200_LOG(1, "Warp3D has no driver for screen mode 0x%lx; using the CPU rasterizer",
                  (unsigned long)mode_id);
        return 0;
    }

    uint32 depth = IGraphics->GetBitMapAttr(friend_bm, BMA_DEPTH);
    if (depth < 15) depth = 24;

    d->hw_bitmap = IGraphics->AllocBitMap(
        (uint32)d->width, (uint32)d->height, depth,
        BMF_DISPLAYABLE | BMF_MINPLANES | BMF_CLEAR,
        friend_bm);
    if (!d->hw_bitmap) {
        R9200_LOG(1, "AllocBitMap %ldx%ld depth=%lu failed; falling back to CPU",
                  (long)d->width, (long)d->height, (unsigned long)depth);
        return 0;
    }

    d->w3d_ctx = IWarp3D->W3D_CreateContextTags(
        &err,
        W3D_CC_BITMAP,     (Tag)d->hw_bitmap,
        W3D_CC_YOFFSET,    0,
        W3D_CC_MODEID,     (Tag)mode_id,
        W3D_CC_DRIVERTYPE, W3D_DRIVER_BEST,
        W3D_CC_FAST,       TRUE,
        TAG_DONE);
    if (!d->w3d_ctx) {
        R9200_LOG(1, "W3D_CreateContextTags failed (err=%ld, mode=0x%lx, depth=%lu); falling back to CPU",
                  (long)err, (unsigned long)mode_id, (unsigned long)depth);
        IGraphics->FreeBitMap(d->hw_bitmap);
        d->hw_bitmap = NULL;
        return 0;
    }

    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_GOURAUD, W3D_ENABLE);
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_DITHERING, W3D_DISABLE);
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_AUTOTEXMANAGEMENT, W3D_ENABLE);
    /* a Z buffer for the depth test: W3D_ZBUFFER does nothing without one */
    uint32 zerr = IWarp3D->W3D_AllocZBuffer(d->w3d_ctx);
    d->w3d_has_z = (zerr == W3D_SUCCESS);
    if (!d->w3d_has_z)
        R9200_LOG(1, "W3D_AllocZBuffer failed (err=%ld); depth-tested draws go to the CPU", (long)zerr);
    d->w3d_active = 1;
    d->hw_dirty   = 0;
    R9200_LOG(1, "Warp3D R200 context active for drawable %ldx%ld",
              (long)d->width, (long)d->height);
    return 1;
}

void r9200_w3d_drawable_destroy(MesaDrawable d)
{
    if (!d) return;
    if (d->w3d_ctx && IWarp3D) {
        IWarp3D->W3D_FreeAllTexObj(d->w3d_ctx);
        if (d->w3d_has_z) IWarp3D->W3D_FreeZBuffer(d->w3d_ctx);
        IWarp3D->W3D_DestroyContext(d->w3d_ctx);
        d->w3d_ctx = NULL;
        d->w3d_has_z = 0;
    }
    if (d->hw_bitmap && IGraphics) {
        IGraphics->FreeBitMap(d->hw_bitmap);
        d->hw_bitmap = NULL;
    }
    d->w3d_active = 0;
}

void r9200_w3d_drawable_resize(MesaDrawable d, int w, int h)
{
    (void)w; (void)h;
    if (!d || !IWarp3D || r9200_force_sw) return;
    r9200_w3d_drawable_destroy(d);
    r9200_w3d_drawable_init(d);
}

void r9200_w3d_tex_destroy(R9200Texture *tex)
{
    if (!tex) return;
    if (tex->w3d_tex && tex->w3d_owner_ctx && IWarp3D) {
        IWarp3D->W3D_FreeTexObj((W3D_Context *)tex->w3d_owner_ctx, (W3D_Texture *)tex->w3d_tex);
    }
    tex->w3d_tex = NULL;
    tex->w3d_owner_ctx = NULL;
    tex->w3d_dirty = 1;
}

/* Upload or update texture in Warp3D VRAM (with POT padding + edge duplication) */
static W3D_Texture *w3d_prepare_tex(MesaDrawable d, R9200Texture *tex,
                                    R9200Sampler *samp,
                                    float *out_u_scale, float *out_v_scale)
{
    int pw, ph;
    uint32 err = 0;

    if (!d || !d->w3d_ctx || !tex || !tex->rgba || tex->width <= 0 || tex->height <= 0)
        return NULL;
    if (tex->width > GL_MAX_TEXTURE_SIZE_R9200 || tex->height > GL_MAX_TEXTURE_SIZE_R9200)
        return NULL;

    /* If texture belonged to an older/destroyed W3D_Context (e.g. after resize), re-create */
    if (tex->w3d_tex && tex->w3d_owner_ctx != d->w3d_ctx) {
        tex->w3d_tex = NULL;
        tex->w3d_owner_ctx = NULL;
        tex->w3d_dirty = 1;
    }

    pw = next_pow2(tex->width);
    ph = next_pow2(tex->height);
    *out_u_scale = (float)tex->width  / (float)pw;
    *out_v_scale = (float)tex->height / (float)ph;

    if (tex->w3d_dirty || !tex->w3d_tex || tex->w3d_pot_w != pw || tex->w3d_pot_h != ph) {
        int realloc_tex = (!tex->w3d_tex || tex->w3d_pot_w != pw || tex->w3d_pot_h != ph);
        if (realloc_tex || !tex->w3d_padded) {
            r9200_free(tex->w3d_padded);
            tex->w3d_padded = (uint8_t *)r9200_calloc((size_t)pw * (size_t)ph, 4);
            if (!tex->w3d_padded) return NULL;
        }
        /* Copy rows + duplicate right/bottom edge by 1 texel for clean CLAMP_TO_EDGE bilinear */
        for (int y = 0; y < tex->height; y++) {
            uint8_t *dst = tex->w3d_padded + (size_t)y * (size_t)pw * 4;
            const uint8_t *src = tex->rgba + (size_t)y * (size_t)tex->width * 4;
            r9200_memcpy(dst, src, (size_t)tex->width * 4);
            if (tex->width < pw) {
                r9200_memcpy(dst + (size_t)tex->width * 4,
                             src + (size_t)(tex->width - 1) * 4, 4);
            }
        }
        if (tex->height < ph) {
            r9200_memcpy(tex->w3d_padded + (size_t)tex->height * (size_t)pw * 4,
                         tex->w3d_padded + (size_t)(tex->height - 1) * (size_t)pw * 4,
                         (size_t)pw * 4);
        }

        if (realloc_tex) {
            if (tex->w3d_tex)
                IWarp3D->W3D_FreeTexObj(d->w3d_ctx, (W3D_Texture *)tex->w3d_tex);
            tex->w3d_tex = IWarp3D->W3D_AllocTexObjTags(
                d->w3d_ctx, &err,
                W3D_ATO_IMAGE,  (Tag)tex->w3d_padded,
                W3D_ATO_FORMAT, W3D_R8G8B8A8,
                W3D_ATO_WIDTH,  (Tag)pw,
                W3D_ATO_HEIGHT, (Tag)ph,
                TAG_DONE);
            tex->w3d_owner_ctx = tex->w3d_tex ? d->w3d_ctx : NULL;
            tex->w3d_pot_w = pw;
            tex->w3d_pot_h = ph;
        } else {
            IWarp3D->W3D_UpdateTexImage(d->w3d_ctx, (W3D_Texture *)tex->w3d_tex,
                                        tex->w3d_padded, 0, NULL);
        }
        tex->w3d_dirty = 0;
    }

    if (!tex->w3d_tex) return NULL;

    /* Apply filter & wrap parameters */
    GLenum minf = samp ? samp->min_filter : tex->min_filter;
    GLenum magf = samp ? samp->mag_filter : tex->mag_filter;
    GLenum ws   = samp ? samp->wrap_s     : tex->wrap_s;
    GLenum wt   = samp ? samp->wrap_t     : tex->wrap_t;

    uint32 w_min = (minf == GL_NEAREST || minf == GL_NEAREST_MIPMAP_NEAREST) ? W3D_NEAREST : W3D_LINEAR;
    uint32 w_mag = (magf == GL_NEAREST) ? W3D_NEAREST : W3D_LINEAR;
    uint32 w_ws  = (ws == GL_REPEAT && tex->width == pw)  ? W3D_REPEAT : W3D_CLAMP;
    uint32 w_wt  = (wt == GL_REPEAT && tex->height == ph) ? W3D_REPEAT : W3D_CLAMP;

    IWarp3D->W3D_SetFilter(d->w3d_ctx, (W3D_Texture *)tex->w3d_tex, w_min, w_mag);
    IWarp3D->W3D_SetWrapMode(d->w3d_ctx, (W3D_Texture *)tex->w3d_tex, w_ws, w_wt, NULL);
    return (W3D_Texture *)tex->w3d_tex;
}

static uint32 gl_zfunc_to_w3d(GLenum f)
{
    switch (f) {
        case GL_NEVER:    return W3D_Z_NEVER;
        case GL_LESS:     return W3D_Z_LESS;
        case GL_LEQUAL:   return W3D_Z_LEQUAL;
        case GL_EQUAL:    return W3D_Z_EQUAL;
        case GL_GEQUAL:   return W3D_Z_GEQUAL;
        case GL_GREATER:  return W3D_Z_GREATER;
        case GL_NOTEQUAL: return W3D_Z_NOTEQUAL;
        default:          return W3D_Z_ALWAYS;
    }
}

static uint32 gl_blend_to_w3d(GLenum f)
{
    switch (f) {
        case GL_ZERO:                return W3D_ZERO;
        case GL_ONE:                 return W3D_ONE;
        case GL_SRC_COLOR:           return W3D_SRC_COLOR;
        case GL_ONE_MINUS_SRC_COLOR: return W3D_ONE_MINUS_SRC_COLOR;
        case GL_DST_COLOR:           return W3D_DST_COLOR;
        case GL_ONE_MINUS_DST_COLOR: return W3D_ONE_MINUS_DST_COLOR;
        case GL_SRC_ALPHA:           return W3D_SRC_ALPHA;
        case GL_ONE_MINUS_SRC_ALPHA: return W3D_ONE_MINUS_SRC_ALPHA;
        case GL_DST_ALPHA:           return W3D_DST_ALPHA;
        case GL_ONE_MINUS_DST_ALPHA: return W3D_ONE_MINUS_DST_ALPHA;
        default:                     return W3D_ONE;
    }
}

void r9200_w3d_sync_from_cpu(MesaDrawable d)
{
    struct RastPort rp;
    if (d && d->r300_active) { r9200_r300_sync_from_cpu(d); return; }
    if (!d || !d->w3d_active || !d->hw_bitmap || !d->cpu_color || !IGraphics) return;
    if (!d->cpu_dirty) return;
    IGraphics->InitRastPort(&rp);
    rp.BitMap = d->hw_bitmap;
    IGraphics->WritePixelArray(d->cpu_color, 0, 0, (uint32)(d->width * 4),
                               PIXF_R8G8B8A8, &rp, 0, 0,
                               (uint32)d->width, (uint32)d->height);
    d->cpu_dirty = 0;
}

void r9200_w3d_sync_to_cpu(MesaDrawable d)
{
    struct RastPort rp;
    if (d && d->r300_active) { r9200_r300_sync_to_cpu(d); return; }
    if (!d || !d->w3d_active || !d->hw_bitmap || !d->cpu_color || !IGraphics) return;
    if (!d->hw_dirty) return;
    if (d->w3d_ctx && IWarp3D) {
        IWarp3D->W3D_FlushFrame(d->w3d_ctx);
        IWarp3D->W3D_WaitIdle(d->w3d_ctx);
    }
    IGraphics->InitRastPort(&rp);
    rp.BitMap = d->hw_bitmap;
    IGraphics->ReadPixelArray(&rp, 0, 0, d->cpu_color, 0, 0,
                              (uint32)(d->width * 4), PIXF_R8G8B8A8,
                              (uint32)d->width, (uint32)d->height);
    d->hw_dirty = 0;
}

int r9200_w3d_clear(MesaContext ctx, MesaDrawable d, GLbitfield mask)
{
    W3D_Scissor sc;
    uint32 argb;
    if (!ctx || !d || !d->w3d_active || !d->w3d_ctx || !IWarp3D) return 0;
    /* no Z buffer: depth is on the CPU, so the whole clear is */
    if ((mask & GL_DEPTH_BUFFER_BIT) && ctx->depth_mask && !d->w3d_has_z) return 0;

    if (d->cpu_dirty && ctx->scissor_enabled)
        r9200_w3d_sync_from_cpu(d);

    if (ctx->scissor_enabled) {
        int sx = ctx->scissor_x;
        int sy = d->height - (ctx->scissor_y + ctx->scissor_h);
        int sw = ctx->scissor_w;
        int sh = ctx->scissor_h;
        if (sx < 0) { sw += sx; sx = 0; }
        if (sy < 0) { sh += sy; sy = 0; }
        if (sx + sw > d->width)  sw = d->width  - sx;
        if (sy + sh > d->height) sh = d->height - sy;
        if (sw <= 0 || sh <= 0) return 1;
        sc.left = sx; sc.top = sy; sc.width = sw; sc.height = sh;
    } else {
        sc.left = 0; sc.top = 0; sc.width = d->width; sc.height = d->height;
    }

    if (IWarp3D->W3D_LockHardware(d->w3d_ctx) != W3D_SUCCESS)
        return 0;

    IWarp3D->W3D_SetDrawRegion(d->w3d_ctx, d->hw_bitmap, 0, &sc);
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_SCISSOR, ctx->scissor_enabled ? W3D_ENABLE : W3D_DISABLE);

    if (mask & GL_COLOR_BUFFER_BIT) {
        uint8 r = (uint8)(r9200_clampf(ctx->clear_r, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8 g = (uint8)(r9200_clampf(ctx->clear_g, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8 b = (uint8)(r9200_clampf(ctx->clear_b, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8 a = (uint8)(r9200_clampf(ctx->clear_a, 0.0f, 1.0f) * 255.0f + 0.5f);
        argb = ((uint32)a << 24) | ((uint32)r << 16) | ((uint32)g << 8) | (uint32)b;
        IWarp3D->W3D_ClearDrawRegion(d->w3d_ctx, argb);
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) && ctx->depth_mask && d->w3d_has_z) {
        W3D_Double zd = (W3D_Double)ctx->clear_depth;
        IWarp3D->W3D_ClearZBuffer(d->w3d_ctx, &zd);
    }

    IWarp3D->W3D_UnLockHardware(d->w3d_ctx);
    d->hw_dirty  = 1;
    d->cpu_dirty = 0;
    return 1;
}

int r9200_w3d_draw_tris(MesaContext ctx, MesaDrawable d,
                        R9200Texture *tex, R9200Sampler *samp,
                        const R9200DrawVert *verts, int num_verts,
                        const uint32_t *indices, int num_indices,
                        int is_indexed, int use_tex, int tex_replace_only)
{
    W3D_Texture *wtex = NULL;
    float u_scale = 1.0f, v_scale = 1.0f;
    W3D_Scissor sc;

    if (!ctx || !d || !d->w3d_active || !d->w3d_ctx || !IWarp3D) return 0;
    if (num_verts <= 0 || num_indices < 3) return 1;

    /* Only GL_FUNC_ADD is supported natively by Warp3D R200 */
    if (ctx->blend_enabled && ctx->blend_eq_rgb != GL_FUNC_ADD)
        return 0;
    /* no Z buffer: the depth test on the CPU */
    if (ctx->depth_test && !d->w3d_has_z)
        return 0;

    if (use_tex && tex) {
        wtex = w3d_prepare_tex(d, tex, samp, &u_scale, &v_scale);
        if (!wtex) return 0;
    }

    if (d->cpu_dirty)
        r9200_w3d_sync_from_cpu(d);

    /* Ensure scratch vertex buffers on context */
    if (num_verts > ctx->scratch_vcap) {
        int ncap = num_verts;
        float   *nxyz  = (float *)r9200_alloc((size_t)ncap * 3 * sizeof(float));
        float   *nuv   = (float *)r9200_alloc((size_t)ncap * 3 * sizeof(float));
        uint8_t *nrgba = (uint8_t *)r9200_alloc((size_t)ncap * 4);
        if (!nxyz || !nuv || !nrgba) {
            r9200_free(nxyz); r9200_free(nuv); r9200_free(nrgba);
            return 0;
        }
        r9200_free(ctx->scratch_xyzw);
        r9200_free(ctx->scratch_uv);
        r9200_free(ctx->scratch_rgba);
        ctx->scratch_xyzw = nxyz;
        ctx->scratch_uv   = nuv;
        ctx->scratch_rgba = nrgba;
        ctx->scratch_vcap = ncap;
    }

    float   *xyz  = ctx->scratch_xyzw;
    float   *uvw  = ctx->scratch_uv;
    uint8_t *rgba = ctx->scratch_rgba;

    for (int i = 0; i < num_verts; i++) {
        xyz[i * 3 + 0] = verts[i].x;
        xyz[i * 3 + 1] = verts[i].y;
        xyz[i * 3 + 2] = verts[i].z;

        uvw[i * 3 + 0] = verts[i].u * u_scale;
        uvw[i * 3 + 1] = verts[i].v * v_scale;
        uvw[i * 3 + 2] = verts[i].inv_w;

        rgba[i * 4 + 0] = (uint8_t)(r9200_clampf(verts[i].r, 0.0f, 1.0f) * 255.0f + 0.5f);
        rgba[i * 4 + 1] = (uint8_t)(r9200_clampf(verts[i].g, 0.0f, 1.0f) * 255.0f + 0.5f);
        rgba[i * 4 + 2] = (uint8_t)(r9200_clampf(verts[i].b, 0.0f, 1.0f) * 255.0f + 0.5f);
        rgba[i * 4 + 3] = (uint8_t)(r9200_clampf(verts[i].a, 0.0f, 1.0f) * 255.0f + 0.5f);
    }

    if (ctx->scissor_enabled) {
        int sx = ctx->scissor_x;
        int sy = d->height - (ctx->scissor_y + ctx->scissor_h);
        int sw = ctx->scissor_w;
        int sh = ctx->scissor_h;
        if (sx < 0) { sw += sx; sx = 0; }
        if (sy < 0) { sh += sy; sy = 0; }
        if (sx + sw > d->width)  sw = d->width  - sx;
        if (sy + sh > d->height) sh = d->height - sy;
        if (sw <= 0 || sh <= 0) return 1;
        sc.left = sx; sc.top = sy; sc.width = sw; sc.height = sh;
    } else {
        sc.left = 0; sc.top = 0; sc.width = d->width; sc.height = d->height;
    }

    if (IWarp3D->W3D_LockHardware(d->w3d_ctx) != W3D_SUCCESS)
        return 0;

    IWarp3D->W3D_SetDrawRegion(d->w3d_ctx, d->hw_bitmap, 0, &sc);
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_SCISSOR, ctx->scissor_enabled ? W3D_ENABLE : W3D_DISABLE);
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_GOURAUD, W3D_ENABLE);
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_ZBUFFER, ctx->depth_test ? W3D_ENABLE : W3D_DISABLE);
    /* GL writes depth only while the test is on */
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_ZBUFFERUPDATE,
                          (ctx->depth_test && ctx->depth_mask) ? W3D_ENABLE : W3D_DISABLE);
    if (ctx->depth_test)
        IWarp3D->W3D_SetZCompareMode(d->w3d_ctx, gl_zfunc_to_w3d(ctx->depth_func));
    IWarp3D->W3D_SetState(d->w3d_ctx, W3D_CULLFACE, ctx->cull_face ? W3D_ENABLE : W3D_DISABLE);
    IWarp3D->W3D_SetFrontFace(d->w3d_ctx, (ctx->front_face == GL_CW) ? W3D_CW : W3D_CCW);
    IWarp3D->W3D_SetColorMask(d->w3d_ctx,
                              ctx->color_mask[0] ? W3D_TRUE : W3D_FALSE,
                              ctx->color_mask[1] ? W3D_TRUE : W3D_FALSE,
                              ctx->color_mask[2] ? W3D_TRUE : W3D_FALSE,
                              ctx->color_mask[3] ? W3D_TRUE : W3D_FALSE);

    if (ctx->blend_enabled) {
        IWarp3D->W3D_SetState(d->w3d_ctx, W3D_BLENDING, W3D_ENABLE);
        IWarp3D->W3D_SetBlendMode(d->w3d_ctx,
                                  gl_blend_to_w3d(ctx->blend_src_rgb),
                                  gl_blend_to_w3d(ctx->blend_dst_rgb));
    } else {
        IWarp3D->W3D_SetState(d->w3d_ctx, W3D_BLENDING, W3D_DISABLE);
    }

    if (wtex) {
        IWarp3D->W3D_SetState(d->w3d_ctx, W3D_TEXMAPPING, W3D_ENABLE);
        IWarp3D->W3D_BindTexture(d->w3d_ctx, 0, wtex);
        IWarp3D->W3D_SetTexEnv(d->w3d_ctx, wtex,
                               tex_replace_only ? W3D_REPLACE : W3D_MODULATE, NULL);
        IWarp3D->W3D_TexCoordPointer(d->w3d_ctx, uvw, 3 * sizeof(float), 0,
                                     sizeof(float), 2 * sizeof(float),
                                     W3D_TEXCOORD_NORMALIZED);
    } else {
        IWarp3D->W3D_SetState(d->w3d_ctx, W3D_TEXMAPPING, W3D_DISABLE);
    }

    IWarp3D->W3D_VertexPointer(d->w3d_ctx, xyz, 3 * sizeof(float), W3D_VERTEX_F_F_F, 0);
    IWarp3D->W3D_ColorPointer(d->w3d_ctx, rgba, 4, W3D_COLOR_UBYTE, W3D_CMODE_RGBA, 0);

    /* The R200 Warp3D driver's array path draws with the texture state of
       the last W3D_DrawTriangle call: without this, textures never show up,
       and once a legacy draw has set one, later array draws keep using it
       (texture, env, on/off). A zero-area legacy triangle with the current
       texture (or none) brings that state up to date and draws nothing. */
    {
        W3D_Triangle tri;
        r9200_memset(&tri, 0, sizeof(tri));
        tri.v1.x = xyz[0]; tri.v1.y = xyz[1]; tri.v1.z = xyz[2]; tri.v1.w = 1.0f;
        tri.v1.color.r = tri.v1.color.g = tri.v1.color.b = tri.v1.color.a = 1.0f;
        tri.v2 = tri.v1;
        tri.v3 = tri.v1;
        tri.tex = wtex;
        IWarp3D->W3D_DrawTriangle(d->w3d_ctx, &tri);
    }

    if (is_indexed && indices) {
        IWarp3D->W3D_DrawElements(d->w3d_ctx, W3D_PRIMITIVE_TRIANGLES,
                                  W3D_INDEX_ULONG, (uint32)num_indices, (void *)indices);
    } else {
        IWarp3D->W3D_DrawArray(d->w3d_ctx, W3D_PRIMITIVE_TRIANGLES, 0, (uint32)num_verts);
    }

    IWarp3D->W3D_UnLockHardware(d->w3d_ctx);
    d->hw_dirty  = 1;
    d->cpu_dirty = 0;
    return 1;
}

int r9200_w3d_present(MesaDrawable d)
{
    if (!d || !d->w3d_active || !d->hw_bitmap || !IGraphics) return 0;

    if (d->cpu_dirty)
        r9200_w3d_sync_from_cpu(d);

    if (d->w3d_ctx && IWarp3D)
        IWarp3D->W3D_FlushFrame(d->w3d_ctx);

    if (!d->is_bitmap && d->window && d->window->RPort) {
        struct Window *win = d->window;
        int ox = (win->Flags & WFLG_GIMMEZEROZERO) ? 0 : win->BorderLeft;
        int oy = (win->Flags & WFLG_GIMMEZEROZERO) ? 0 : win->BorderTop;
        IGraphics->BltBitMapRastPort(d->hw_bitmap, 0, 0, win->RPort,
                                     (WORD)ox, (WORD)oy,
                                     (WORD)d->width, (WORD)d->height, 0xC0);
        return 1;
    } else if (d->is_bitmap && d->user_bitmap) {
        IGraphics->BltBitMap(d->hw_bitmap, 0, 0, d->user_bitmap, 0, 0,
                             d->width, d->height, 0xC0, 0xFF, NULL);
        return 1;
    }
    return 0;
}

#else /* Host stubs for unit testing */

int  r9200_w3d_global_init(void) { return 0; }
int  r9200_w3d_available(void) { return 0; }
void r9200_w3d_global_shutdown(void) {}
int  r9200_w3d_drawable_init(MesaDrawable d) { (void)d; return 0; }
void r9200_w3d_drawable_resize(MesaDrawable d, int w, int h) { (void)d; (void)w; (void)h; }
void r9200_w3d_drawable_destroy(MesaDrawable d) { (void)d; }
void r9200_w3d_tex_destroy(R9200Texture *tex) { (void)tex; }
int  r9200_w3d_clear(MesaContext ctx, MesaDrawable d, GLbitfield mask) { (void)ctx; (void)d; (void)mask; return 0; }
int  r9200_w3d_draw_tris(MesaContext ctx, MesaDrawable d, R9200Texture *tex, R9200Sampler *samp,
                         const R9200DrawVert *verts, int num_verts,
                         const uint32_t *indices, int num_indices,
                         int is_indexed, int use_tex, int tex_replace_only)
{
    (void)ctx; (void)d; (void)tex; (void)samp; (void)verts; (void)num_verts;
    (void)indices; (void)num_indices; (void)is_indexed; (void)use_tex; (void)tex_replace_only;
    return 0;
}
void r9200_w3d_sync_to_cpu(MesaDrawable d) { (void)d; }
void r9200_w3d_sync_from_cpu(MesaDrawable d) { (void)d; }
int  r9200_w3d_present(MesaDrawable d) { (void)d; return 0; }

#endif /* __amigaos4__ */
