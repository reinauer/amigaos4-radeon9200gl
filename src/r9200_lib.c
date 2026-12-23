/* SPDX-License-Identifier: MIT */
/*
 * amigaos4-radeon9200gl — Native mesa.library (v1.2 ABI) for AmigaOS 4.1 FE
 * on ATI Radeon 9200 (RV280 / R200) using Warp3D hardware acceleration with
 * a GLES 3.0 / GL 3.3 frontend and CPU shader/rasterizer fallback.
 */
#include "r9200_internal.h"
#include "r9200_libc.h"
#include "r9200_abi_gen.h"

#ifdef __amigaos4__
#include <exec/exec.h>
#include <exec/resident.h>
#include <dos/dos.h>
#include <graphics/gfx.h>
#include <graphics/gfxbase.h>
#include <intuition/intuition.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/utility.h>
#include <interfaces/mesa.h>

#define VERSION   1
#define REVISION  2
#define VSTRING   "mesa.library 1.2 (23.12.2026) [Radeon 9200-9800 / Warp3D + CPU]\r\n"

struct ExecIFace      *IExec      = NULL;
struct Library        *DOSBase    = NULL;
struct DOSIFace       *IDOS       = NULL;
struct Library        *GfxBase    = NULL;
struct GraphicsIFace  *IGraphics  = NULL;
struct Library        *IntuitionBase = NULL;
struct IntuitionIFace *IIntuition = NULL;
struct Library        *UtilityBase = NULL;
struct UtilityIFace   *IUtility   = NULL;

struct R9200MesaBase {
    struct Library lib;
    BPTR           seglist;
};

static APTR s_global_mutex = NULL;

/* Per-task current context slot table */
#define R9200_MAX_TASK_SLOTS 64
typedef struct R9200TaskSlot {
    struct Task *task;
    MesaContext  ctx;
} R9200TaskSlot;

static R9200TaskSlot s_task_slots[R9200_MAX_TASK_SLOTS];

void r9200_lock(void)
{
    if (IExec && s_global_mutex)
        IExec->MutexObtain(s_global_mutex);
}

void r9200_unlock(void)
{
    if (IExec && s_global_mutex)
        IExec->MutexRelease(s_global_mutex);
}

static void set_task_ctx(MesaContext ctx)
{
    struct Task *me = IExec->FindTask(NULL);
    int i, empty = -1;
    r9200_lock();
    for (i = 0; i < R9200_MAX_TASK_SLOTS; i++) {
        if (s_task_slots[i].task == me) {
            s_task_slots[i].ctx = ctx;
            if (!ctx) s_task_slots[i].task = NULL;
            r9200_unlock();
            return;
        }
        if (empty < 0 && s_task_slots[i].task == NULL)
            empty = i;
    }
    if (ctx && empty >= 0) {
        s_task_slots[empty].task = me;
        s_task_slots[empty].ctx  = ctx;
    }
    r9200_unlock();
}

static void clear_ctx_from_all_tasks(MesaContext ctx)
{
    int i;
    r9200_lock();
    for (i = 0; i < R9200_MAX_TASK_SLOTS; i++) {
        if (s_task_slots[i].ctx == ctx) {
            s_task_slots[i].ctx  = NULL;
            s_task_slots[i].task = NULL;
        }
    }
    r9200_unlock();
}

MesaContext r9200_get_current_ctx(void)
{
    struct Task *me = IExec->FindTask(NULL);
    int i;
    for (i = 0; i < R9200_MAX_TASK_SLOTS; i++) {
        if (s_task_slots[i].task == me)
            return s_task_slots[i].ctx;
    }
    return NULL;
}

#else /* Host build */

static MesaContext s_host_ctx = NULL;

void r9200_lock(void) {}
void r9200_unlock(void) {}

static void set_task_ctx(MesaContext ctx) { s_host_ctx = ctx; }
static void clear_ctx_from_all_tasks(MesaContext ctx)
{
    if (s_host_ctx == ctx) s_host_ctx = NULL;
}

MesaContext r9200_get_current_ctx(void) { return s_host_ctx; }

#endif /* __amigaos4__ */

void r9200_set_error(MesaContext ctx, GLenum err)
{
    if (ctx && ctx->last_error == GL_NO_ERROR)
        ctx->last_error = err;
}

/* --------------------------------------------------------------------------
 * Drawable sizing & backing store helpers
 * -------------------------------------------------------------------------- */

static int drawable_alloc_cpu(MesaDrawable d, int w, int h)
{
    size_t npix;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    npix = (size_t)w * (size_t)h;

    if (d->cpu_color)   { r9200_free(d->cpu_color);   d->cpu_color   = NULL; }
    if (d->cpu_depth)   { r9200_free(d->cpu_depth);   d->cpu_depth   = NULL; }
    if (d->cpu_stencil) { r9200_free(d->cpu_stencil); d->cpu_stencil = NULL; }

    d->cpu_color   = (uint8_t *)r9200_calloc(npix, 4);
    d->cpu_depth   = (float *)r9200_alloc(npix * sizeof(float));
    d->cpu_stencil = (uint8_t *)r9200_calloc(npix, 1);
    if (!d->cpu_color || !d->cpu_depth || !d->cpu_stencil) {
        r9200_free(d->cpu_color);   d->cpu_color   = NULL;
        r9200_free(d->cpu_depth);   d->cpu_depth   = NULL;
        r9200_free(d->cpu_stencil); d->cpu_stencil = NULL;
        return 0;
    }
    for (size_t i = 0; i < npix; i++)
        d->cpu_depth[i] = 1.0f;

    d->width  = w;
    d->height = h;
    d->cpu_dirty = 0;
    d->hw_dirty  = 0;
    d->r300_z_cpu_valid = 1;   /* depth starts out on the CPU (all 1.0) */
    d->r300_z_gpu_valid = 0;
    return 1;
}

void r9200_drawable_sync_size(MesaDrawable d)
{
    int nw = 0, nh = 0;
    if (!d) return;
#ifdef __amigaos4__
    if (!d->is_bitmap && d->window) {
        struct Window *win = d->window;
        if (win->Flags & WFLG_GIMMEZEROZERO) {
            nw = win->GZZWidth;
            nh = win->GZZHeight;
        } else {
            nw = win->Width  - win->BorderLeft - win->BorderRight;
            nh = win->Height - win->BorderTop  - win->BorderBottom;
        }
    } else if (d->is_bitmap && d->user_bitmap && IGraphics) {
        nw = (int)IGraphics->GetBitMapAttr(d->user_bitmap, BMA_WIDTH);
        nh = (int)IGraphics->GetBitMapAttr(d->user_bitmap, BMA_HEIGHT);
    }
#else
    nw = d->width;
    nh = d->height;
#endif
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    if (nw != d->width || nh != d->height) {
        R9200_LOG(1, "Drawable resize %ldx%ld -> %ldx%ld",
                  (long)d->width, (long)d->height, (long)nw, (long)nh);
        drawable_alloc_cpu(d, nw, nh);
        r9200_w3d_drawable_resize(d, nw, nh);
        r9200_r300_drawable_resize(d);
    }
}

/* --------------------------------------------------------------------------
 * Core lifecycle implementation (shared by OS4 MesaIFace and host tests)
 * -------------------------------------------------------------------------- */

static MesaStatus parse_drawable_tags(const struct TagItem *tags, int *out_double_buf)
{
    *out_double_buf = 1;
#ifdef __amigaos4__
    if (!tags) return MESA_STATUS_OK;
    const struct TagItem *t = tags;
    while (t->ti_Tag != TAG_DONE) {
        if (t->ti_Tag == TAG_MORE) {
            t = (const struct TagItem *)t->ti_Data;
            if (!t) break;
            continue;
        }
        if (t->ti_Tag == TAG_SKIP) {
            t += 1 + t->ti_Data;
            continue;
        }
        if (t->ti_Tag == TAG_IGNORE) {
            t++;
            continue;
        }
        switch (t->ti_Tag) {
            case MESA_DRAWABLE_RED_BITS:
            case MESA_DRAWABLE_GREEN_BITS:
            case MESA_DRAWABLE_BLUE_BITS:
            case MESA_DRAWABLE_ALPHA_BITS:
            case MESA_DRAWABLE_DEPTH_BITS:
            case MESA_DRAWABLE_STENCIL_BITS:
                if (t->ti_Data > 32) return MESA_STATUS_UNSUPPORTED;
                break;
            case MESA_DRAWABLE_SAMPLES:
                if (t->ti_Data > 1) return MESA_STATUS_UNSUPPORTED;
                break;
            case MESA_DRAWABLE_DOUBLE_BUFFERED:
                *out_double_buf = (t->ti_Data != 0) ? 1 : 0;
                break;
            default:
                R9200_LOG(1, "Unsupported drawable tag 0x%08lx", (unsigned long)t->ti_Tag);
                return MESA_STATUS_UNSUPPORTED;
        }
        t++;
    }
#else
    (void)tags;
#endif
    return MESA_STATUS_OK;
}

MesaStatus r9200_create_window_drawable(struct Window *window, const struct TagItem *tags,
                                        MesaDrawable *out_drawable)
{
    MesaDrawable d;
    MesaStatus st;
    int dbl = 1;
    int w = 640, h = 480;

    if (!out_drawable) return MESA_STATUS_BAD_ARGUMENT;
    *out_drawable = NULL;
#ifdef __amigaos4__
    if (!window) return MESA_STATUS_BAD_ARGUMENT;
#endif

    st = parse_drawable_tags(tags, &dbl);
    if (st != MESA_STATUS_OK) return st;

    d = (MesaDrawable)r9200_calloc(1, sizeof(*d));
    if (!d) return MESA_STATUS_NO_MEMORY;

    d->is_bitmap = 0;
    d->window = window;
    d->double_buffered = dbl;

#ifdef __amigaos4__
    if (window->Flags & WFLG_GIMMEZEROZERO) {
        w = window->GZZWidth;
        h = window->GZZHeight;
    } else {
        w = window->Width  - window->BorderLeft - window->BorderRight;
        h = window->Height - window->BorderTop  - window->BorderBottom;
    }
#endif
    if (w < 1) w = 1;
    if (h < 1) h = 1;

    if (!drawable_alloc_cpu(d, w, h)) {
        r9200_free(d);
        return MESA_STATUS_NO_MEMORY;
    }

    if (!r9200_w3d_drawable_init(d))
        r9200_r300_drawable_init(d);
    R9200_LOG(1, "Created window drawable %ldx%ld (dbl=%ld)", (long)w, (long)h, (long)dbl);
    *out_drawable = d;
    return MESA_STATUS_OK;
}

MesaStatus r9200_create_bitmap_drawable(struct BitMap *bitmap, const struct TagItem *tags,
                                        MesaDrawable *out_drawable)
{
    MesaDrawable d;
    MesaStatus st;
    int dbl = 1;
    int w = 640, h = 480;

    if (!out_drawable) return MESA_STATUS_BAD_ARGUMENT;
    *out_drawable = NULL;
#ifdef __amigaos4__
    if (!bitmap) return MESA_STATUS_BAD_ARGUMENT;
#endif

    st = parse_drawable_tags(tags, &dbl);
    if (st != MESA_STATUS_OK) return st;

    d = (MesaDrawable)r9200_calloc(1, sizeof(*d));
    if (!d) return MESA_STATUS_NO_MEMORY;

    d->is_bitmap = 1;
    d->user_bitmap = bitmap;
    d->double_buffered = dbl;

#ifdef __amigaos4__
    if (IGraphics) {
        w = (int)IGraphics->GetBitMapAttr(bitmap, BMA_WIDTH);
        h = (int)IGraphics->GetBitMapAttr(bitmap, BMA_HEIGHT);
    }
#endif
    if (w < 1) w = 1;
    if (h < 1) h = 1;

    if (!drawable_alloc_cpu(d, w, h)) {
        r9200_free(d);
        return MESA_STATUS_NO_MEMORY;
    }

    if (!r9200_w3d_drawable_init(d))
        r9200_r300_drawable_init(d);
    *out_drawable = d;
    return MESA_STATUS_OK;
}

#ifndef __amigaos4__
/* Host-only helper to create an offscreen test drawable of exact dimensions */
MesaStatus r9200_create_host_drawable(int w, int h, MesaDrawable *out_drawable)
{
    MesaDrawable d;
    if (!out_drawable || w < 1 || h < 1) return MESA_STATUS_BAD_ARGUMENT;
    d = (MesaDrawable)r9200_calloc(1, sizeof(*d));
    if (!d) return MESA_STATUS_NO_MEMORY;
    d->double_buffered = 1;
    if (!drawable_alloc_cpu(d, w, h)) {
        r9200_free(d);
        return MESA_STATUS_NO_MEMORY;
    }
    *out_drawable = d;
    return MESA_STATUS_OK;
}
#endif

MesaStatus r9200_set_drawable_bitmap(MesaDrawable drawable, struct BitMap *bitmap)
{
    if (!drawable || !drawable->is_bitmap || !bitmap)
        return MESA_STATUS_BAD_ARGUMENT;
    drawable->user_bitmap = bitmap;
    r9200_drawable_sync_size(drawable);
    return MESA_STATUS_OK;
}

MesaStatus r9200_destroy_drawable(MesaDrawable drawable)
{
    if (!drawable) return MESA_STATUS_BAD_ARGUMENT;
    r9200_w3d_drawable_destroy(drawable);
    r9200_r300_drawable_destroy(drawable);
    r9200_free(drawable->cpu_color);
    r9200_free(drawable->cpu_depth);
    r9200_free(drawable->cpu_stencil);
    r9200_free(drawable);
    return MESA_STATUS_OK;
}

MesaStatus r9200_create_context(MesaDrawable drawable, const struct TagItem *tags,
                                MesaContext *out_context)
{
    MesaContext ctx;
    MesaAPI api = MESA_API_GLES2;
    MesaProfile profile = MESA_PROFILE_ES;
    uint32_t major = 2, minor = 0;
#ifdef __amigaos4__
    uint32_t flags = 0;
#endif

    if (!out_context || !drawable) return MESA_STATUS_BAD_ARGUMENT;
    *out_context = NULL;

#ifdef __amigaos4__
    if (tags) {
        const struct TagItem *t = tags;
        while (t->ti_Tag != TAG_DONE) {
            if (t->ti_Tag == TAG_MORE) {
                t = (const struct TagItem *)t->ti_Data;
                if (!t) break;
                continue;
            }
            if (t->ti_Tag == TAG_SKIP) { t += 1 + t->ti_Data; continue; }
            if (t->ti_Tag == TAG_IGNORE) { t++; continue; }
            switch (t->ti_Tag) {
                case MESA_CONTEXT_API:
                    api = (MesaAPI)t->ti_Data;
                    break;
                case MESA_CONTEXT_PROFILE:
                    profile = (MesaProfile)t->ti_Data;
                    break;
                case MESA_CONTEXT_MAJOR_VERSION:
                    major = (uint32_t)t->ti_Data;
                    break;
                case MESA_CONTEXT_MINOR_VERSION:
                    minor = (uint32_t)t->ti_Data;
                    break;
                case MESA_CONTEXT_FLAGS:
                    flags = (uint32_t)t->ti_Data;
                    if (flags != 0) return MESA_STATUS_UNSUPPORTED;
                    break;
                case MESA_CONTEXT_SHARE_WITH:
                    /* Accepted (single-client sharing) */
                    break;
                default:
                    R9200_LOG(1, "Unsupported context tag 0x%08lx", (unsigned long)t->ti_Tag);
                    return MESA_STATUS_UNSUPPORTED;
            }
            t++;
        }
    }
#else
    (void)tags;
    major = 3; minor = 0;
#endif

    /* Accept GLES 2.0-3.2 and desktop OpenGL 1.x-4.6 requests so modern
     * wgpu/mesa.library clients (like the Craft suite requesting GLES 3.1)
     * succeed cleanly while glGetString(GL_VERSION) truthfully reports
     * OpenGL ES 3.0 / OpenGL 3.3 feature levels.
     */
    if (api == MESA_API_GLES2) {
        if (major > 3 || (major == 3 && minor > 2)) {
            R9200_LOG(1, "Rejecting unsupported GLES %lu.%lu",
                      (unsigned long)major, (unsigned long)minor);
            return MESA_STATUS_UNSUPPORTED;
        }
        if (major < 2) { major = 2; minor = 0; }
    } else if (api == MESA_API_OPENGL) {
        if (major > 4 || (major == 4 && minor > 6)) {
            R9200_LOG(1, "Rejecting unsupported OpenGL %lu.%lu",
                      (unsigned long)major, (unsigned long)minor);
            return MESA_STATUS_UNSUPPORTED;
        }
    } else {
        return MESA_STATUS_UNSUPPORTED;
    }

    ctx = (MesaContext)r9200_calloc(1, sizeof(*ctx));
    if (!ctx) return MESA_STATUS_NO_MEMORY;

    ctx->api           = api;
    ctx->profile       = profile;
    ctx->major_version = major;
    ctx->minor_version = minor;
    ctx->last_error    = GL_NO_ERROR;

    /* Default GL state */
    ctx->vp_x = 0; ctx->vp_y = 0;
    ctx->vp_w = drawable->width;
    ctx->vp_h = drawable->height;
    ctx->vp_initialized = 0;
    ctx->depth_near = 0.0f;
    ctx->depth_far  = 1.0f;

    ctx->scissor_enabled = GL_FALSE;
    ctx->scissor_x = 0; ctx->scissor_y = 0;
    ctx->scissor_w = drawable->width;
    ctx->scissor_h = drawable->height;

    ctx->clear_r = 0.0f; ctx->clear_g = 0.0f; ctx->clear_b = 0.0f; ctx->clear_a = 0.0f;
    ctx->clear_depth   = 1.0f;
    ctx->clear_stencil = 0;

    ctx->blend_enabled   = GL_FALSE;
    ctx->blend_src_rgb   = GL_ONE;
    ctx->blend_dst_rgb   = GL_ZERO;
    ctx->blend_src_alpha = GL_ONE;
    ctx->blend_dst_alpha = GL_ZERO;
    ctx->blend_eq_rgb    = GL_FUNC_ADD;
    ctx->blend_eq_alpha  = GL_FUNC_ADD;

    ctx->depth_test  = GL_FALSE;
    ctx->depth_mask  = GL_TRUE;
    ctx->depth_func  = GL_LESS;
    ctx->cull_face   = GL_FALSE;
    ctx->cull_mode   = GL_BACK;
    ctx->front_face  = GL_CCW;
    ctx->color_mask[0] = GL_TRUE;
    ctx->color_mask[1] = GL_TRUE;
    ctx->color_mask[2] = GL_TRUE;
    ctx->color_mask[3] = GL_TRUE;
    ctx->dither      = GL_TRUE;

    ctx->unpack_alignment = 4;
    ctx->pack_alignment   = 4;

    for (int i = 0; i < R9200_MAX_ATTRIBS; i++) {
        ctx->default_attrib[i][0] = 0.0f;
        ctx->default_attrib[i][1] = 0.0f;
        ctx->default_attrib[i][2] = 0.0f;
        ctx->default_attrib[i][3] = 1.0f;
    }

    ctx->next_buf_id    = 1;
    ctx->next_vao_id    = 1;
    ctx->next_tex_id    = 1;
    ctx->next_samp_id   = 1;
    ctx->next_rbo_id    = 1;
    ctx->next_fbo_id    = 1;
    ctx->next_shader_id = 1;
    ctx->next_prog_id   = 1;

    r9200_fixed_init(ctx);

    R9200_LOG(1, "Created context api=%ld profile=%ld ver=%lu.%lu",
              (long)api, (long)profile, (unsigned long)major, (unsigned long)minor);

    *out_context = ctx;
    return MESA_STATUS_OK;
}

MesaStatus r9200_destroy_context(MesaContext ctx)
{
    if (!ctx) return MESA_STATUS_BAD_ARGUMENT;
    clear_ctx_from_all_tasks(ctx);
    r9200_objects_destroy_all(ctx);
    r9200_shader_destroy_all(ctx);
    r9200_free(ctx->imm_verts);
    r9200_free(ctx->scratch_xyzw);
    r9200_free(ctx->scratch_uv);
    r9200_free(ctx->scratch_rgba);
    r9200_free(ctx->scratch_idx);
    R9200_LOG(1, "Destroyed context (hw_draws=%lu, sw_draws=%lu)",
              (unsigned long)ctx->hw_draws, (unsigned long)ctx->sw_draws);
    r9200_free(ctx);
    return MESA_STATUS_OK;
}

MesaStatus r9200_make_current(MesaContext ctx, MesaDrawable draw, MesaDrawable read)
{
    if (!ctx) {
        set_task_ctx(NULL);
        return MESA_STATUS_OK;
    }
    if (!draw) return MESA_STATUS_BAD_ARGUMENT;
    ctx->draw_surface = draw;
    ctx->read_surface = read ? read : draw;
    r9200_drawable_sync_size(draw);
    if (!ctx->vp_initialized) {
        ctx->vp_x = 0; ctx->vp_y = 0;
        ctx->vp_w = draw->width;
        ctx->vp_h = draw->height;
        ctx->scissor_x = 0; ctx->scissor_y = 0;
        ctx->scissor_w = draw->width;
        ctx->scissor_h = draw->height;
        ctx->vp_initialized = 1;
    }
    set_task_ctx(ctx);
    return MESA_STATUS_OK;
}

MesaStatus r9200_unbind_current(void)
{
    set_task_ctx(NULL);
    return MESA_STATUS_OK;
}

MesaStatus r9200_swap_buffers(MesaDrawable drawable)
{
    if (!drawable) return MESA_STATUS_BAD_ARGUMENT;

    if (!r9200_w3d_present(drawable) && !r9200_r300_present(drawable)) {
#ifdef __amigaos4__
        /* Pure CPU fallback presentation via graphics.library WritePixelArray */
        if (drawable->cpu_color && IGraphics) {
            if (!drawable->is_bitmap && drawable->window && drawable->window->RPort) {
                struct Window *win = drawable->window;
                int ox = (win->Flags & WFLG_GIMMEZEROZERO) ? 0 : win->BorderLeft;
                int oy = (win->Flags & WFLG_GIMMEZEROZERO) ? 0 : win->BorderTop;
                IGraphics->WritePixelArray(drawable->cpu_color,
                                           0, 0,
                                           (uint32)(drawable->width * 4),
                                           PIXF_R8G8B8A8,
                                           win->RPort,
                                           (uint32)ox, (uint32)oy,
                                           (uint32)drawable->width,
                                           (uint32)drawable->height);
            } else if (drawable->is_bitmap && drawable->user_bitmap) {
                struct RastPort rp;
                IGraphics->InitRastPort(&rp);
                rp.BitMap = drawable->user_bitmap;
                IGraphics->WritePixelArray(drawable->cpu_color,
                                           0, 0,
                                           (uint32)(drawable->width * 4),
                                           PIXF_R8G8B8A8,
                                           &rp,
                                           0, 0,
                                           (uint32)drawable->width,
                                           (uint32)drawable->height);
            }
        }
#endif
    }

    drawable->frame_count++;
    r9200_drawable_sync_size(drawable);
    return MESA_STATUS_OK;
}

/* --------------------------------------------------------------------------
 * AmigaOS 4 Resident & MesaIFace entrypoints
 * -------------------------------------------------------------------------- */
#ifdef __amigaos4__

int32 _start(void)
{
    return RETURN_FAIL;
}

uint32 APICALL _r9200_Obtain(struct MesaIFace *Self)
{
    return ++Self->Data.RefCount;
}

uint32 APICALL _r9200_Release(struct MesaIFace *Self)
{
    return --Self->Data.RefCount;
}

MesaStatus APICALL _r9200_MesaCreateWindowDrawable(struct MesaIFace *Self, struct Window *window,
                                                   const struct TagItem *tags, MesaDrawable *out_drawable)
{
    (void)Self;
    return r9200_create_window_drawable(window, tags, out_drawable);
}

MesaStatus APICALL _r9200_MesaDestroyDrawable(struct MesaIFace *Self, MesaDrawable drawable)
{
    (void)Self;
    return r9200_destroy_drawable(drawable);
}

MesaStatus APICALL _r9200_MesaCreateContext(struct MesaIFace *Self, MesaDrawable drawable,
                                            const struct TagItem *tags, MesaContext *out_context)
{
    (void)Self;
    return r9200_create_context(drawable, tags, out_context);
}

MesaStatus APICALL _r9200_MesaDestroyContext(struct MesaIFace *Self, MesaContext context)
{
    (void)Self;
    return r9200_destroy_context(context);
}

MesaStatus APICALL _r9200_MesaMakeCurrent(struct MesaIFace *Self, MesaContext context,
                                          MesaDrawable draw, MesaDrawable read)
{
    (void)Self;
    return r9200_make_current(context, draw, read);
}

MesaStatus APICALL _r9200_MesaUnbindCurrent(struct MesaIFace *Self)
{
    (void)Self;
    return r9200_unbind_current();
}

MesaStatus APICALL _r9200_MesaSwapBuffers(struct MesaIFace *Self, MesaDrawable drawable)
{
    (void)Self;
    return r9200_swap_buffers(drawable);
}

MesaGLProc APICALL _r9200_MesaGetProcAddress(struct MesaIFace *Self, const char *name)
{
    (void)Self;
    return r9200_lookup_proc(name);
}

MesaStatus APICALL _r9200_MesaCreateBitmapDrawable(struct MesaIFace *Self, struct BitMap *bitmap,
                                                   const struct TagItem *tags, MesaDrawable *out_drawable)
{
    (void)Self;
    return r9200_create_bitmap_drawable(bitmap, tags, out_drawable);
}

MesaStatus APICALL _r9200_MesaSetDrawableBitmap(struct MesaIFace *Self, MesaDrawable drawable,
                                                struct BitMap *bitmap)
{
    (void)Self;
    return r9200_set_drawable_bitmap(drawable, bitmap);
}

static uint32 _mgr_Obtain(struct LibraryManagerInterface *Self)  { return ++Self->Data.RefCount; }
static uint32 _mgr_Release(struct LibraryManagerInterface *Self) { return --Self->Data.RefCount; }

static const struct Resident lib_res;

static struct Library *libOpen(struct LibraryManagerInterface *Self, uint32 version)
{
    struct Library *base = Self->Data.LibBase;
    (void)version;
    base->lib_OpenCnt++;
    base->lib_Flags &= ~LIBF_DELEXP;
    return base;
}

static APTR libExpunge(struct LibraryManagerInterface *Self)
{
    struct R9200MesaBase *base = (struct R9200MesaBase *)Self->Data.LibBase;
    APTR seg;

    if (base->lib.lib_OpenCnt) {
        base->lib.lib_Flags |= LIBF_DELEXP;
        return NULL;
    }

    seg = (APTR)base->seglist;
    IExec->Remove((struct Node *)base);

    r9200_w3d_global_shutdown();
    r9200_r300_global_shutdown();

    if (s_global_mutex) {
        IExec->FreeSysObject(ASOT_MUTEX, s_global_mutex);
        s_global_mutex = NULL;
    }
    if (IUtility)      { IExec->DropInterface((struct Interface *)IUtility);      IUtility = NULL; }
    if (UtilityBase)   { IExec->CloseLibrary(UtilityBase);                        UtilityBase = NULL; }
    if (IIntuition)    { IExec->DropInterface((struct Interface *)IIntuition);    IIntuition = NULL; }
    if (IntuitionBase) { IExec->CloseLibrary(IntuitionBase);                      IntuitionBase = NULL; }
    if (IGraphics)     { IExec->DropInterface((struct Interface *)IGraphics);     IGraphics = NULL; }
    if (GfxBase)       { IExec->CloseLibrary(GfxBase);                            GfxBase = NULL; }
    if (IDOS)          { IExec->DropInterface((struct Interface *)IDOS);          IDOS = NULL; }
    if (DOSBase)       { IExec->CloseLibrary(DOSBase);                            DOSBase = NULL; }

    IExec->DeleteLibrary((struct Library *)base);
    return seg;
}

static APTR libClose(struct LibraryManagerInterface *Self)
{
    struct Library *base = Self->Data.LibBase;
    if (base->lib_OpenCnt > 0)
        base->lib_OpenCnt--;
    if (base->lib_OpenCnt == 0 && (base->lib_Flags & LIBF_DELEXP))
        return libExpunge(Self);
    return NULL;
}

static struct Library *libInit(struct Library *lb, APTR seglist, struct Interface *exec)
{
    struct R9200MesaBase *base = (struct R9200MesaBase *)lb;

    IExec = (struct ExecIFace *)exec;
    base->lib.lib_Node.ln_Type = NT_LIBRARY;
    base->lib.lib_Node.ln_Pri  = 0;
    base->lib.lib_Node.ln_Name = (STRPTR)lib_res.rt_Name;
    base->lib.lib_Flags        = LIBF_SUMUSED | LIBF_CHANGED;
    base->lib.lib_Version      = VERSION;
    base->lib.lib_Revision     = REVISION;
    base->lib.lib_IdString     = (STRPTR)VSTRING;
    base->seglist              = (BPTR)seglist;

    DOSBase = IExec->OpenLibrary("dos.library", 50);
    if (DOSBase) IDOS = (struct DOSIFace *)IExec->GetInterface(DOSBase, "main", 1, NULL);

    GfxBase = IExec->OpenLibrary("graphics.library", 50);
    if (GfxBase) IGraphics = (struct GraphicsIFace *)IExec->GetInterface(GfxBase, "main", 1, NULL);

    IntuitionBase = IExec->OpenLibrary("intuition.library", 50);
    if (IntuitionBase) IIntuition = (struct IntuitionIFace *)IExec->GetInterface(IntuitionBase, "main", 1, NULL);

    UtilityBase = IExec->OpenLibrary("utility.library", 50);
    if (UtilityBase) IUtility = (struct UtilityIFace *)IExec->GetInterface(UtilityBase, "main", 1, NULL);

    if (!IGraphics || !IIntuition || !IUtility) {
        if (IUtility)      IExec->DropInterface((struct Interface *)IUtility);
        if (UtilityBase)   IExec->CloseLibrary(UtilityBase);
        if (IIntuition)    IExec->DropInterface((struct Interface *)IIntuition);
        if (IntuitionBase) IExec->CloseLibrary(IntuitionBase);
        if (IGraphics)     IExec->DropInterface((struct Interface *)IGraphics);
        if (GfxBase)       IExec->CloseLibrary(GfxBase);
        if (IDOS)          IExec->DropInterface((struct Interface *)IDOS);
        if (DOSBase)       IExec->CloseLibrary(DOSBase);
        return NULL;
    }

    s_global_mutex = IExec->AllocSysObjectTags(ASOT_MUTEX,
                                               ASOMUTEX_Recursive, TRUE,
                                               TAG_DONE);
    r9200_memset(s_task_slots, 0, sizeof(s_task_slots));
    r9200_srgb_init();
    r9200_env_init();
    r9200_chip_detect();
    if (!r9200_w3d_global_init())
        r9200_r300_global_init();

    IExec->DebugPrintF("[mesa.r9200] %s", VSTRING);
    return (struct Library *)base;
}

static const APTR manager_vectors[] = {
    (APTR)_mgr_Obtain, (APTR)_mgr_Release, NULL, NULL,
    (APTR)libOpen, (APTR)libClose, (APTR)libExpunge, NULL,
    (APTR)-1
};

static const struct TagItem managerTags[] = {
    { MIT_Name,        (Tag)"__library"     },
    { MIT_VectorTable, (Tag)manager_vectors },
    { MIT_Version,     1                    },
    { TAG_DONE,        0                    }
};

static const struct TagItem mainTags[] = {
    { MIT_Name,        (Tag)"main"             },
    { MIT_VectorTable, (Tag)r9200_main_vectors },
    { MIT_Version,     1                       },
    { TAG_DONE,        0                       }
};

static const CONST_APTR interfaces[] = { managerTags, mainTags, NULL };

static const struct TagItem createTags[] = {
    { CLT_DataSize,   sizeof(struct R9200MesaBase) },
    { CLT_InitFunc,   (Tag)libInit                 },
    { CLT_Interfaces, (Tag)interfaces              },
    { TAG_DONE,       0                            }
};

static const struct Resident lib_res __attribute__((used)) = {
    RTC_MATCHWORD,
    (struct Resident *)&lib_res,
    (APTR)(&lib_res + 1),
    RTF_NATIVE | RTF_AUTOINIT,
    VERSION,
    NT_LIBRARY,
    0,
    "mesa.library",
    VSTRING,
    (APTR)createTags
};

static const char verstag[] __attribute__((used)) = "\0$VER: " VSTRING;

#endif /* __amigaos4__ */
