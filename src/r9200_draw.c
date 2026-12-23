/* SPDX-License-Identifier: MIT */
#include "r9200_internal.h"
#include "r9200_libc.h"

/* --------------------------------------------------------------------------
 * Attribute fetch helpers (handles VBO + client arrays + all GLES3 types)
 * -------------------------------------------------------------------------- */

static int type_size(GLenum type)
{
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:  return 1;
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
        case GL_HALF_FLOAT:     return 2;
        case GL_INT:
        case GL_UNSIGNED_INT:
        case GL_FLOAT:          return 4;
        case GL_DOUBLE:         return 8;
        default:                return 4;
    }
}

static const uint8_t *attrib_elem_ptr(MesaContext ctx, const R9200Attrib *a, uint32_t vtx)
{
    int stride;
    const uint8_t *base;
    if (!a) return NULL;
    stride = a->stride ? a->stride : (a->size * type_size(a->type));
    if (a->buffer_id != 0) {
        R9200Buffer *b = r9200_find_buffer(ctx, a->buffer_id);
        if (!b || !b->data) return NULL;
        size_t off = (size_t)a->offset + (size_t)vtx * (size_t)stride;
        if (off >= b->size) return NULL;
        return b->data + off;
    }
    base = (const uint8_t *)a->offset;
    if (!base) return NULL;
    return base + (size_t)vtx * (size_t)stride;
}

static void fetch_attrib_4f(MesaContext ctx, const R9200Attrib *a, int loc, uint32_t vtx, float out[4])
{
    const uint8_t *p;
    out[0] = ctx->default_attrib[loc][0];
    out[1] = ctx->default_attrib[loc][1];
    out[2] = ctx->default_attrib[loc][2];
    out[3] = ctx->default_attrib[loc][3];
    if (!a || !a->enabled) return;
    p = attrib_elem_ptr(ctx, a, vtx);
    if (!p) return;

    int comps = a->size;
    if (comps < 1) comps = 1;
    if (comps > 4) comps = 4;

    for (int i = 0; i < comps; i++) {
        switch (a->type) {
            case GL_FLOAT:
                out[i] = ((const float *)p)[i];
                break;
            case GL_UNSIGNED_BYTE:
                out[i] = a->normalized ? (((const uint8_t *)p)[i] / 255.0f)
                                       : (float)((const uint8_t *)p)[i];
                break;
            case GL_BYTE:
                out[i] = a->normalized ? r9200_clampf(((const int8_t *)p)[i] / 127.0f, -1.0f, 1.0f)
                                       : (float)((const int8_t *)p)[i];
                break;
            case GL_UNSIGNED_SHORT:
                out[i] = a->normalized ? (((const uint16_t *)p)[i] / 65535.0f)
                                       : (float)((const uint16_t *)p)[i];
                break;
            case GL_SHORT:
                out[i] = a->normalized ? r9200_clampf(((const int16_t *)p)[i] / 32767.0f, -1.0f, 1.0f)
                                       : (float)((const int16_t *)p)[i];
                break;
            case GL_UNSIGNED_INT:
                out[i] = a->normalized ? ((float)((const uint32_t *)p)[i] / 4294967295.0f)
                                       : (float)((const uint32_t *)p)[i];
                break;
            case GL_INT:
                out[i] = (float)((const int32_t *)p)[i];
                break;
            default:
                break;
        }
    }
}

static void fetch_attrib_rgba_u8(MesaContext ctx, const R9200Attrib *a, uint32_t vtx, uint8_t out[4])
{
    const uint8_t *p;
    out[0] = out[1] = out[2] = out[3] = 255;
    if (!a || !a->enabled) return;
    p = attrib_elem_ptr(ctx, a, vtx);
    if (!p) return;
    /* egui::Color32 is [r, g, b, a] in memory byte order on both big- and little-endian CPUs */
    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
    out[3] = p[3];
}

static void mat4_mul_vec4(const float m[16], const float v[4], float out[4])
{
    out[0] = m[0]*v[0] + m[4]*v[1] + m[8]*v[2]  + m[12]*v[3];
    out[1] = m[1]*v[0] + m[5]*v[1] + m[9]*v[2]  + m[13]*v[3];
    out[2] = m[2]*v[0] + m[6]*v[1] + m[10]*v[2] + m[14]*v[3];
    out[3] = m[3]*v[0] + m[7]*v[1] + m[11]*v[2] + m[15]*v[3];
}

/* Convert GL clip coords -> render-target screen coords */
static void clip_to_rt(MesaContext ctx, const R9200RenderTarget *rt,
                       float cx, float cy, float cz, float cw,
                       R9200DrawVert *dv)
{
    float inv_w = (r9200_fabsf(cw) > 1e-7f) ? (1.0f / cw) : 1.0f;
    float nx = cx * inv_w;
    float ny = cy * inv_w;
    float nz = cz * inv_w;
    float sx = (float)ctx->vp_x + (nx * 0.5f + 0.5f) * (float)ctx->vp_w;
    float sy_gl = (float)ctx->vp_y + (ny * 0.5f + 0.5f) * (float)ctx->vp_h;
    float sy = rt->is_default_fbo ? ((float)rt->height - sy_gl) : sy_gl;
    float sz = ctx->depth_near + (nz * 0.5f + 0.5f) * (ctx->depth_far - ctx->depth_near);
    dv->x = sx;
    dv->y = sy;
    dv->z = r9200_clampf(sz, 0.0f, 1.0f);
    dv->inv_w = inv_w;
}

/* Build triangle index list from any GL primitive mode */
static int build_tri_indices(GLenum mode, const uint32_t *raw_idx, int count,
                             uint32_t **out_buf, int *out_cap)
{
    int max_tris = 0;
    if (count < 3) return 0;
    switch (mode) {
        case GL_TRIANGLES:      max_tris = count / 3; break;
        case GL_TRIANGLE_STRIP: max_tris = count - 2; break;
        case GL_TRIANGLE_FAN:   max_tris = count - 2; break;
        case GL_QUADS:          max_tris = (count / 4) * 2; break;
        default:                return 0;
    }
    int need = max_tris * 3;
    if (need <= 0) return 0;
    if (need > *out_cap) {
        uint32_t *nb = (uint32_t *)r9200_realloc(*out_buf, (size_t)(*out_cap) * sizeof(uint32_t),
                                                 (size_t)need * sizeof(uint32_t));
        if (!nb) return 0;
        *out_buf = nb;
        *out_cap = need;
    }
    uint32_t *dst = *out_buf;
    int out_n = 0;

    if (mode == GL_TRIANGLES) {
        for (int i = 0; i + 2 < count; i += 3) {
            dst[out_n++] = raw_idx ? raw_idx[i]     : (uint32_t)i;
            dst[out_n++] = raw_idx ? raw_idx[i + 1] : (uint32_t)(i + 1);
            dst[out_n++] = raw_idx ? raw_idx[i + 2] : (uint32_t)(i + 2);
        }
    } else if (mode == GL_TRIANGLE_STRIP) {
        for (int i = 0; i + 2 < count; i++) {
            uint32_t i0 = raw_idx ? raw_idx[i]     : (uint32_t)i;
            uint32_t i1 = raw_idx ? raw_idx[i + 1] : (uint32_t)(i + 1);
            uint32_t i2 = raw_idx ? raw_idx[i + 2] : (uint32_t)(i + 2);
            if (i & 1) { dst[out_n++] = i0; dst[out_n++] = i2; dst[out_n++] = i1; }
            else       { dst[out_n++] = i0; dst[out_n++] = i1; dst[out_n++] = i2; }
        }
    } else if (mode == GL_TRIANGLE_FAN) {
        uint32_t i0 = raw_idx ? raw_idx[0] : 0;
        for (int i = 1; i + 1 < count; i++) {
            dst[out_n++] = i0;
            dst[out_n++] = raw_idx ? raw_idx[i]     : (uint32_t)i;
            dst[out_n++] = raw_idx ? raw_idx[i + 1] : (uint32_t)(i + 1);
        }
    } else if (mode == GL_QUADS) {
        for (int i = 0; i + 3 < count; i += 4) {
            uint32_t a = raw_idx ? raw_idx[i]     : (uint32_t)i;
            uint32_t b = raw_idx ? raw_idx[i + 1] : (uint32_t)(i + 1);
            uint32_t c = raw_idx ? raw_idx[i + 2] : (uint32_t)(i + 2);
            uint32_t d = raw_idx ? raw_idx[i + 3] : (uint32_t)(i + 3);
            dst[out_n++] = a; dst[out_n++] = b; dst[out_n++] = c;
            dst[out_n++] = a; dst[out_n++] = c; dst[out_n++] = d;
        }
    }
    return out_n;
}

static R9200Texture *get_bound_sampler_tex(MesaContext ctx, R9200Program *prog, R9200Sampler **out_samp)
{
    int unit = 0;
    if (out_samp) *out_samp = NULL;
    if (prog && prog->sampler_loc >= 0 && prog->sampler_loc < prog->num_uniforms)
        unit = prog->uniforms[prog->sampler_loc].val.i[0];
    if (unit < 0 || unit >= R9200_MAX_TEX_UNITS) unit = 0;
    if (out_samp) *out_samp = r9200_find_sampler(ctx, ctx->bound_sampler[unit]);
    return r9200_find_texture(ctx, ctx->bound_tex_2d[unit]);
}

/* --------------------------------------------------------------------------
 * Dispatch transformed triangles to Warp3D (R200), the R300 backend, or the CPU
 * -------------------------------------------------------------------------- */

static void submit_tris(MesaContext ctx, R9200RenderTarget *rt,
                        R9200Texture *tex, R9200Sampler *samp,
                        const R9200DrawVert *verts, int num_verts,
                        const uint32_t *tri_idx, int num_tri_idx,
                        int use_tex, int tex_replace_only,
                        int conv_gamma_to_linear, int conv_linear_to_srgb)
{
    if (num_tri_idx < 3 || num_verts <= 0) return;

    /* Hardware fast path: default FBO + Warp3D active + standard gamma/direct color */
    int can_w3d = (rt->is_default_fbo && rt->drawable && !r9200_force_sw &&
                   (!conv_gamma_to_linear || r9200_no_srgb) &&
                   (!conv_linear_to_srgb || r9200_no_srgb));

    if (can_w3d && use_tex && tex) {
        if (tex->width > GL_MAX_TEXTURE_SIZE_R9200 || tex->height > GL_MAX_TEXTURE_SIZE_R9200)
            can_w3d = 0;
    }

    /* R300 (Radeon 9500-9800): the native backend, same conditions */
    if (can_w3d && rt->drawable->r300_active) {
        if (r9200_r300_draw_tris(ctx, rt->drawable, tex, samp,
                                 verts, num_verts, tri_idx, num_tri_idx, use_tex)) {
            ctx->hw_draws++;
            return;
        }
        can_w3d = 0;
    }

    if (can_w3d) {
        if (r9200_w3d_draw_tris(ctx, rt->drawable, tex, samp,
                                verts, num_verts, tri_idx, num_tri_idx,
                                1, use_tex, tex_replace_only)) {
            ctx->hw_draws++;
            return;
        }
    }

    /* CPU fallback path: ensure coherent backbuffer first (on the R300
       also the depth buffer, which may be newer on the GPU) */
    if (rt->is_default_fbo && rt->drawable &&
        (rt->drawable->hw_dirty || !rt->drawable->r300_z_cpu_valid))
        r9200_w3d_sync_to_cpu(rt->drawable);

    r9200_sw_draw_tris(ctx, rt, tex, samp,
                       verts, num_verts, tri_idx, num_tri_idx,
                       1, use_tex,
                       conv_gamma_to_linear && !r9200_no_srgb,
                       conv_linear_to_srgb && !r9200_no_srgb);
    if (rt->tex) rt->tex->w3d_dirty = 1;
    if (rt->is_default_fbo && rt->drawable) {
        rt->drawable->cpu_dirty = 1;
        rt->drawable->hw_dirty  = 0;
        if (ctx->depth_test && ctx->depth_mask)
            rt->drawable->r300_z_gpu_valid = 0;
    }
    ctx->sw_draws++;
}

/* --------------------------------------------------------------------------
 * Core draw execution (shared by glDrawArrays & glDrawElements)
 * -------------------------------------------------------------------------- */

static void execute_draw(MesaContext ctx, GLenum mode,
                         int is_indexed, GLint first, GLsizei count,
                         GLenum index_type, const void *indices_ptr, GLint basevertex)
{
    R9200RenderTarget rt;
    R9200Program *prog;
    R9200VAO *vao;

    if (!ctx || count <= 0 || ctx->rasterizer_discard) return;
    if (!r9200_get_render_target(ctx, ctx->bound_draw_fbo, &rt)) return;

    prog = r9200_find_program(ctx, ctx->bound_program);
    vao  = r9200_find_vao(ctx, ctx->bound_vao);

    /* Special fast-path: wgpu-hal::gles fullscreen present pass (gl_VertexID) */
    if (prog && (prog->pipe_kind == R9200_PIPE_WGPU_PRESENT ||
                 prog->pipe_kind == R9200_PIPE_WGPU_PRESENT_SRGB)) {
        R9200Sampler *samp = NULL;
        R9200Texture *src_tex = get_bound_sampler_tex(ctx, prog, &samp);
        if (!src_tex || !src_tex->rgba) return;

        int do_srgb = (prog->pipe_kind == R9200_PIPE_WGPU_PRESENT_SRGB) && !r9200_no_srgb;
        /* When targeting FBO 0 without sRGB conversion (or no_srgb=1), blit via Warp3D quad */
        if (rt.is_default_fbo && rt.drawable && !r9200_force_sw && !do_srgb &&
            src_tex->width <= GL_MAX_TEXTURE_SIZE_R9200 &&
            src_tex->height <= GL_MAX_TEXTURE_SIZE_R9200) {
            float x0 = (float)ctx->vp_x;
            float x1 = (float)(ctx->vp_x + ctx->vp_w);
            float y0 = (float)(rt.height - (ctx->vp_y + ctx->vp_h));
            float y1 = (float)(rt.height - ctx->vp_y);
            float v_top = prog->present_neg_uv ? 0.0f : 1.0f;
            float v_bot = prog->present_neg_uv ? 1.0f : 0.0f;
            R9200DrawVert q[4] = {
                { x0, y0, 0.0f, 1.0f, 0.0f, v_top, 1,1,1,1 },
                { x1, y0, 0.0f, 1.0f, 1.0f, v_top, 1,1,1,1 },
                { x1, y1, 0.0f, 1.0f, 1.0f, v_bot, 1,1,1,1 },
                { x0, y1, 0.0f, 1.0f, 0.0f, v_bot, 1,1,1,1 }
            };
            uint32_t qi[6] = { 0, 1, 2, 0, 2, 3 };
            if (r9200_w3d_draw_tris(ctx, rt.drawable, src_tex, samp, q, 4, qi, 6, 1, 1, 1)) {
                ctx->hw_draws++;
                return;
            }
            if (rt.drawable->r300_active &&
                r9200_r300_draw_tris(ctx, rt.drawable, src_tex, samp, q, 4, qi, 6, 1)) {
                ctx->hw_draws++;
                return;
            }
        }
        /* Fast direct CPU present blit (with 4096-entry linear->sRGB LUT if needed) */
        if (rt.is_default_fbo && rt.drawable && rt.drawable->hw_dirty)
            r9200_w3d_sync_to_cpu(rt.drawable);
        r9200_sw_present_blit(ctx, &rt, src_tex, do_srgb, prog->present_neg_uv);
        if (rt.tex) rt.tex->w3d_dirty = 1;
        if (rt.is_default_fbo && rt.drawable) {
            rt.drawable->cpu_dirty = 1;
            rt.drawable->hw_dirty  = 0;
        }
        ctx->sw_draws++;
        return;
    }

    /* Decode raw indices and find min/max vertex range */
    uint32_t *raw_idx = NULL;
    uint32_t min_v = 0, max_v = 0;

    if (is_indexed) {
        const uint8_t *ib_base = NULL;
        GLuint ebo_id = vao ? vao->element_buffer : ctx->bound_element_buf;
        if (ebo_id != 0) {
            R9200Buffer *eb = r9200_find_buffer(ctx, ebo_id);
            if (!eb || !eb->data) return;
            ib_base = eb->data + (uintptr_t)indices_ptr;
        } else {
            ib_base = (const uint8_t *)indices_ptr;
            if (!ib_base) return;
        }
        raw_idx = (uint32_t *)r9200_alloc((size_t)count * sizeof(uint32_t));
        if (!raw_idx) return;

        min_v = 0xFFFFFFFFu;
        max_v = 0;
        for (int i = 0; i < count; i++) {
            uint32_t idx = 0;
            if (index_type == GL_UNSIGNED_BYTE)       idx = ((const uint8_t *)ib_base)[i];
            else if (index_type == GL_UNSIGNED_SHORT) idx = ((const uint16_t *)ib_base)[i];
            else                                      idx = ((const uint32_t *)ib_base)[i];
            idx = (uint32_t)((int32_t)idx + basevertex);
            raw_idx[i] = idx;
            if (idx < min_v) min_v = idx;
            if (idx > max_v) max_v = idx;
        }
        if (min_v > max_v) { r9200_free(raw_idx); return; }
        /* Rebase indices relative to min_v */
        for (int i = 0; i < count; i++) raw_idx[i] -= min_v;
    } else {
        min_v = (uint32_t)first;
        max_v = (uint32_t)(first + count - 1);
    }

    int num_verts = (int)(max_v - min_v + 1);
    if (num_verts <= 0 || num_verts > 262144) {
        r9200_free(raw_idx);
        return;
    }

    /* Triangulate indices */
    int num_tri_idx = build_tri_indices(mode, raw_idx, count, &ctx->scratch_idx, &ctx->scratch_icap);
    r9200_free(raw_idx);
    if (num_tri_idx < 3) return;

    R9200DrawVert *dverts = (R9200DrawVert *)r9200_alloc((size_t)num_verts * sizeof(R9200DrawVert));
    if (!dverts) return;

    /* ----------------------------------------------------------------------
     * Pipeline 1: egui-wgpu (Craft suite UI & page renderer!)
     * ---------------------------------------------------------------------- */
    if (prog && (prog->pipe_kind == R9200_PIPE_EGUI_GAMMA ||
                 prog->pipe_kind == R9200_PIPE_EGUI_LINEAR)) {
        float screen_w = (float)ctx->vp_w;
        float screen_h = (float)ctx->vp_h;
        /* Read screen_size (vec2 at offset 0) from bound UBO */
        if (prog->ubo_locals_idx >= 0 && prog->ubo_locals_idx < prog->num_ubo_blocks) {
            GLuint bind = prog->ubo_blocks[prog->ubo_locals_idx].binding;
            if (bind < R9200_MAX_UBO_BINDINGS) {
                R9200Buffer *ub = r9200_find_buffer(ctx, ctx->ubo_bindings[bind].buffer_id);
                size_t uoff = (size_t)ctx->ubo_bindings[bind].offset;
                if (ub && ub->data && uoff + 8 <= ub->size) {
                    const float *uf = (const float *)(ub->data + uoff);
                    if (uf[0] > 0.5f && uf[1] > 0.5f) {
                        screen_w = uf[0];
                        screen_h = uf[1];
                    }
                }
            }
        }
        float inv_sw = 2.0f / screen_w;
        float inv_sh = 2.0f / screen_h;

        const R9200Attrib *a_pos = (vao && prog->loc_pos >= 0) ? &vao->attribs[prog->loc_pos] : NULL;
        const R9200Attrib *a_uv  = (vao && prog->loc_uv  >= 0) ? &vao->attribs[prog->loc_uv]  : NULL;
        const R9200Attrib *a_col = (vao && prog->loc_color >= 0) ? &vao->attribs[prog->loc_color] : NULL;

        for (int i = 0; i < num_verts; i++) {
            uint32_t vi = min_v + (uint32_t)i;
            float p[4], uv[4];
            fetch_attrib_4f(ctx, a_pos, prog->loc_pos >= 0 ? prog->loc_pos : 0, vi, p);
            fetch_attrib_4f(ctx, a_uv,  prog->loc_uv  >= 0 ? prog->loc_uv  : 1, vi, uv);

            float nx = p[0] * inv_sw - 1.0f;
            float ny = 1.0f - p[1] * inv_sh;
            if (prog->flip_y_adjust) ny = -ny;
            clip_to_rt(ctx, &rt, nx, ny, 0.0f, 1.0f, &dverts[i]);
            dverts[i].u = uv[0];
            dverts[i].v = uv[1];

            if (a_col && a_col->enabled && (a_col->is_integer || a_col->type == GL_UNSIGNED_INT)) {
                uint8_t c[4];
                fetch_attrib_rgba_u8(ctx, a_col, vi, c);
                dverts[i].r = (float)c[0] * (1.0f / 255.0f);
                dverts[i].g = (float)c[1] * (1.0f / 255.0f);
                dverts[i].b = (float)c[2] * (1.0f / 255.0f);
                dverts[i].a = (float)c[3] * (1.0f / 255.0f);
            } else if (a_col && a_col->enabled) {
                float cf[4];
                fetch_attrib_4f(ctx, a_col, prog->loc_color, vi, cf);
                dverts[i].r = cf[0]; dverts[i].g = cf[1]; dverts[i].b = cf[2]; dverts[i].a = cf[3];
            } else {
                dverts[i].r = dverts[i].g = dverts[i].b = dverts[i].a = 1.0f;
            }
        }

        R9200Sampler *samp = NULL;
        R9200Texture *tex = get_bound_sampler_tex(ctx, prog, &samp);
        int conv_lin = (prog->pipe_kind == R9200_PIPE_EGUI_LINEAR);
        submit_tris(ctx, &rt, tex, samp, dverts, num_verts,
                    ctx->scratch_idx, num_tri_idx,
                    tex != NULL, 0, conv_lin, 0);
        r9200_free(dverts);
        return;
    }

    /* ----------------------------------------------------------------------
     * Pipeline 2: Generic shader program (SIMPLE_TEX / SIMPLE_COLOR / SOLID)
     * ---------------------------------------------------------------------- */
    if (prog) {
        const float *mvp = NULL;
        float solid_col[4] = { 1, 1, 1, 1 };
        if (prog->has_mvp && prog->mvp_loc >= 0)
            mvp = prog->uniforms[prog->mvp_loc].val.f;
        if (prog->has_color_uni && prog->color_uni_loc >= 0)
            r9200_memcpy(solid_col, prog->uniforms[prog->color_uni_loc].val.f, 16);

        const R9200Attrib *a_pos = (vao && prog->loc_pos >= 0) ? &vao->attribs[prog->loc_pos] : NULL;
        const R9200Attrib *a_uv  = (vao && prog->loc_uv  >= 0) ? &vao->attribs[prog->loc_uv]  : NULL;
        const R9200Attrib *a_col = (vao && prog->loc_color >= 0) ? &vao->attribs[prog->loc_color] : NULL;

        for (int i = 0; i < num_verts; i++) {
            uint32_t vi = min_v + (uint32_t)i;
            float p[4], cp[4], uv[4] = { 0, 0, 0, 1 }, cf[4] = { 1, 1, 1, 1 };
            fetch_attrib_4f(ctx, a_pos, prog->loc_pos >= 0 ? prog->loc_pos : 0, vi, p);
            if (mvp) mat4_mul_vec4(mvp, p, cp);
            else     { cp[0] = p[0]; cp[1] = p[1]; cp[2] = p[2]; cp[3] = p[3]; }
            if (prog->flip_y_adjust) cp[1] = -cp[1];
            clip_to_rt(ctx, &rt, cp[0], cp[1], cp[2], cp[3], &dverts[i]);

            if (a_uv && a_uv->enabled) fetch_attrib_4f(ctx, a_uv, prog->loc_uv, vi, uv);
            dverts[i].u = uv[0]; dverts[i].v = uv[1];

            if (a_col && a_col->enabled) {
                fetch_attrib_4f(ctx, a_col, prog->loc_color, vi, cf);
                dverts[i].r = cf[0]; dverts[i].g = cf[1]; dverts[i].b = cf[2]; dverts[i].a = cf[3];
            } else {
                dverts[i].r = solid_col[0]; dverts[i].g = solid_col[1];
                dverts[i].b = solid_col[2]; dverts[i].a = solid_col[3];
            }
        }

        R9200Sampler *samp = NULL;
        R9200Texture *tex = (prog->pipe_kind == R9200_PIPE_SIMPLE_TEX)
                            ? get_bound_sampler_tex(ctx, prog, &samp) : NULL;
        submit_tris(ctx, &rt, tex, samp, dverts, num_verts,
                    ctx->scratch_idx, num_tri_idx,
                    tex != NULL, 0, 0, 0);
        r9200_free(dverts);
        return;
    }

    /* ----------------------------------------------------------------------
     * Pipeline 3: Legacy Fixed-Function client arrays (glDrawArrays w/ prog 0)
     * ---------------------------------------------------------------------- */
    {
        float mvp[16];
        r9200_fixed_get_mvp(ctx, mvp);
        R9200Attrib ap = ctx->ff_vert_ptr;  ap.enabled = ctx->ff_vert_arr;
        R9200Attrib ac = ctx->ff_color_ptr; ac.enabled = ctx->ff_color_arr;
        R9200Attrib at = ctx->ff_tex_ptr;   at.enabled = ctx->ff_tex_arr;

        for (int i = 0; i < num_verts; i++) {
            uint32_t vi = min_v + (uint32_t)i;
            float p[4] = { 0, 0, 0, 1 }, cp[4], uv[4] = { 0, 0, 0, 1 }, cf[4];
            cf[0] = ctx->cur_color[0]; cf[1] = ctx->cur_color[1];
            cf[2] = ctx->cur_color[2]; cf[3] = ctx->cur_color[3];
            if (ap.enabled) fetch_attrib_4f(ctx, &ap, 0, vi, p);
            if (ap.size == 2) { p[2] = 0.0f; p[3] = 1.0f; }
            else if (ap.size == 3) { p[3] = 1.0f; }
            mat4_mul_vec4(mvp, p, cp);
            clip_to_rt(ctx, &rt, cp[0], cp[1], cp[2], cp[3], &dverts[i]);

            if (at.enabled) fetch_attrib_4f(ctx, &at, 1, vi, uv);
            dverts[i].u = uv[0]; dverts[i].v = uv[1];
            if (ac.enabled) fetch_attrib_4f(ctx, &ac, 2, vi, cf);
            dverts[i].r = cf[0]; dverts[i].g = cf[1]; dverts[i].b = cf[2]; dverts[i].a = cf[3];
        }

        R9200Texture *tex = ctx->ff_tex2d_enabled ? r9200_find_texture(ctx, ctx->bound_tex_2d[0]) : NULL;
        submit_tris(ctx, &rt, tex, NULL, dverts, num_verts,
                    ctx->scratch_idx, num_tri_idx,
                    tex != NULL, 0, 0, 0);
        r9200_free(dverts);
    }
}

/* Immediate-mode fixed-function helper called by glEnd() */
void r9200_draw_fixed_verts(MesaContext ctx, GLenum mode, const R9200ImmVert *verts, int count)
{
    R9200RenderTarget rt;
    float mvp[16];
    if (!ctx || !verts || count < 3) return;
    if (!r9200_get_render_target(ctx, ctx->bound_draw_fbo, &rt)) return;

    int num_tri_idx = build_tri_indices(mode, NULL, count, &ctx->scratch_idx, &ctx->scratch_icap);
    if (num_tri_idx < 3) return;

    R9200DrawVert *dverts = (R9200DrawVert *)r9200_alloc((size_t)count * sizeof(R9200DrawVert));
    if (!dverts) return;

    r9200_fixed_get_mvp(ctx, mvp);
    for (int i = 0; i < count; i++) {
        float p[4] = { verts[i].x, verts[i].y, verts[i].z, verts[i].w };
        float cp[4];
        mat4_mul_vec4(mvp, p, cp);
        clip_to_rt(ctx, &rt, cp[0], cp[1], cp[2], cp[3], &dverts[i]);
        dverts[i].u = verts[i].u; dverts[i].v = verts[i].v;
        dverts[i].r = verts[i].r; dverts[i].g = verts[i].g;
        dverts[i].b = verts[i].b; dverts[i].a = verts[i].a;
    }

    R9200Texture *tex = ctx->ff_tex2d_enabled ? r9200_find_texture(ctx, ctx->bound_tex_2d[0]) : NULL;
    submit_tris(ctx, &rt, tex, NULL, dverts, count,
                ctx->scratch_idx, num_tri_idx,
                tex != NULL, 0, 0, 0);
    r9200_free(dverts);
}

/* --------------------------------------------------------------------------
 * Public OpenGL draw entry points
 * -------------------------------------------------------------------------- */

void r9200_glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    execute_draw(r9200_get_current_ctx(), mode, 0, first, count, GL_UNSIGNED_INT, NULL, 0);
}

void r9200_glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instancecount)
{
    if (instancecount <= 0) return;
    execute_draw(r9200_get_current_ctx(), mode, 0, first, count, GL_UNSIGNED_INT, NULL, 0);
}

void r9200_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    execute_draw(r9200_get_current_ctx(), mode, 1, 0, count, type, indices, 0);
}

void r9200_glDrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type,
                                    const void *indices, GLint basevertex)
{
    execute_draw(r9200_get_current_ctx(), mode, 1, 0, count, type, indices, basevertex);
}

void r9200_glDrawRangeElements(GLenum mode, GLuint start, GLuint end,
                               GLsizei count, GLenum type, const void *indices)
{
    (void)start; (void)end;
    execute_draw(r9200_get_current_ctx(), mode, 1, 0, count, type, indices, 0);
}

void r9200_glDrawRangeElementsBaseVertex(GLenum mode, GLuint start, GLuint end,
                                         GLsizei count, GLenum type, const void *indices,
                                         GLint basevertex)
{
    (void)start; (void)end;
    execute_draw(r9200_get_current_ctx(), mode, 1, 0, count, type, indices, basevertex);
}

void r9200_glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type,
                                   const void *indices, GLsizei instancecount)
{
    if (instancecount <= 0) return;
    execute_draw(r9200_get_current_ctx(), mode, 1, 0, count, type, indices, 0);
}

void r9200_glDrawElementsInstancedBaseVertex(GLenum mode, GLsizei count, GLenum type,
                                             const void *indices, GLsizei instancecount,
                                             GLint basevertex)
{
    if (instancecount <= 0) return;
    execute_draw(r9200_get_current_ctx(), mode, 1, 0, count, type, indices, basevertex);
}
