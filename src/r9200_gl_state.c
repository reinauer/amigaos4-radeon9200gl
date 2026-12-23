/* SPDX-License-Identifier: MIT */
#include "r9200_internal.h"
#include "r9200_libc.h"

/* Extensions advertised to GLES 3.0 / GL 3.3 clients (e.g. wgpu_hal::gles) */
static const char *const s_extensions[] = {
    "GL_EXT_texture_format_BGRA8888",
    "GL_OES_vertex_array_object",
    "GL_OES_element_index_uint",
    "GL_OES_rgb8_rgba8",
    "GL_EXT_sRGB",
    "GL_EXT_sRGB_write_control",
    "GL_EXT_color_buffer_half_float",
    "GL_OES_texture_float_linear",
    "GL_OES_texture_half_float_linear",
    "GL_KHR_debug",
    "GL_ARB_ES3_compatibility",
    "GL_ARB_framebuffer_object",
    "GL_ARB_vertex_array_object",
    "GL_ARB_uniform_buffer_object",
    "GL_ARB_sampler_objects",
    "GL_ARB_texture_storage",
    "GL_ARB_sync"
};

#define NUM_EXTS ((int)(sizeof(s_extensions) / sizeof(s_extensions[0])))

static const char s_extensions_joined[] =
    "GL_EXT_texture_format_BGRA8888 "
    "GL_OES_vertex_array_object "
    "GL_OES_element_index_uint "
    "GL_OES_rgb8_rgba8 "
    "GL_EXT_sRGB "
    "GL_EXT_sRGB_write_control "
    "GL_EXT_color_buffer_half_float "
    "GL_OES_texture_float_linear "
    "GL_OES_texture_half_float_linear "
    "GL_KHR_debug "
    "GL_ARB_ES3_compatibility "
    "GL_ARB_framebuffer_object "
    "GL_ARB_vertex_array_object "
    "GL_ARB_uniform_buffer_object "
    "GL_ARB_sampler_objects "
    "GL_ARB_texture_storage "
    "GL_ARB_sync";

/* --------------------------------------------------------------------------
 * Queries
 * -------------------------------------------------------------------------- */

GLenum r9200_glGetError(void)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return GL_NO_ERROR;
    GLenum e = ctx->last_error;
    ctx->last_error = GL_NO_ERROR;
    return e;
}

/* "ATI Mobility Radeon 9600/9700 (RV350/RV360 / Software)" and
   "OpenGL ES 3.0 Mesa 26.1.5 (Mobility Radeon 9600/9700)", made once from the
   chip found at library init */
static char s_renderer[96];
static char s_version_es[96];
static char s_version_gl[96];

static void str_cat(char *dst, size_t cap, const char *src)
{
    size_t n = r9200_strlen(dst);
    while (*src && n + 1 < cap) dst[n++] = *src++;
    dst[n] = 0;
}

const char *r9200_renderer_string(void)
{
    s_renderer[0] = 0;
    str_cat(s_renderer, sizeof(s_renderer), r9200_chip->name);
    if (r9200_chip->family != R9200_FAMILY_NONE) {
        str_cat(s_renderer, sizeof(s_renderer), " (");
        str_cat(s_renderer, sizeof(s_renderer), r9200_chip->codename);
        str_cat(s_renderer, sizeof(s_renderer),
                r9200_w3d_available() ? " / Warp3D + SW)" :
                r9200_r300_available() ? " / R300 + SW)" : " / Software)");
    }
    return s_renderer;
}

const char *r9200_version_string(int desktop_gl)
{
    char *buf = desktop_gl ? s_version_gl : s_version_es;
    const char *name = r9200_chip->name;
    if (name[0] == 'A' && name[1] == 'T' && name[2] == 'I' && name[3] == ' ')
        name += 4;
    buf[0] = 0;
    str_cat(buf, 96, desktop_gl ? "3.3 (Compatibility Profile) Mesa 26.1.5 ("
                                : "OpenGL ES 3.0 Mesa 26.1.5 (");
    str_cat(buf, 96, name);
    str_cat(buf, 96, ")");
    return buf;
}

const GLubyte *r9200_glGetString(GLenum name)
{
    MesaContext ctx = r9200_get_current_ctx();
    switch (name) {
        case GL_VENDOR:
            return (const GLubyte *)"amigaos4-radeon9200gl";
        case GL_RENDERER:
            return (const GLubyte *)r9200_renderer_string();
        case GL_VERSION:
            return (const GLubyte *)r9200_version_string(ctx && ctx->api == MESA_API_OPENGL);
        case GL_SHADING_LANGUAGE_VERSION:
            if (ctx && ctx->api == MESA_API_OPENGL)
                return (const GLubyte *)"3.30";
            return (const GLubyte *)"OpenGL ES GLSL ES 3.00";
        case GL_EXTENSIONS:
            return (const GLubyte *)s_extensions_joined;
        default:
            r9200_set_error(ctx, GL_INVALID_ENUM);
            return NULL;
    }
}

const GLubyte *r9200_glGetStringi(GLenum name, GLuint index)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (name == GL_EXTENSIONS) {
        if ((int)index < NUM_EXTS)
            return (const GLubyte *)s_extensions[index];
        r9200_set_error(ctx, GL_INVALID_VALUE);
        return NULL;
    }
    r9200_set_error(ctx, GL_INVALID_ENUM);
    return NULL;
}

void r9200_glGetIntegerv(GLenum pname, GLint *data)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!data) return;

    switch (pname) {
        case GL_MAJOR_VERSION:
            *data = (ctx && ctx->api == MESA_API_OPENGL) ? 3 : 3;
            return;
        case GL_MINOR_VERSION:
            *data = (ctx && ctx->api == MESA_API_OPENGL) ? 3 : 0;
            return;
        case GL_NUM_EXTENSIONS:
            *data = NUM_EXTS;
            return;
        case GL_CONTEXT_FLAGS:
            *data = 0;
            return;
        case GL_CONTEXT_PROFILE_MASK:
            *data = (ctx && ctx->api == MESA_API_OPENGL) ? 2 /* COMPAT */ : 0;
            return;
        case GL_MAX_TEXTURE_SIZE:
        case GL_MAX_CUBE_MAP_TEXTURE_SIZE:
        case GL_MAX_RENDERBUFFER_SIZE:
            *data = GL_MAX_TEXTURE_SIZE_R9200;
            return;
        case GL_MAX_3D_TEXTURE_SIZE:
        case GL_MAX_ARRAY_TEXTURE_LAYERS:
            *data = 256;
            return;
        case GL_MAX_VIEWPORT_DIMS:
            data[0] = GL_MAX_TEXTURE_SIZE_R9200;
            data[1] = GL_MAX_TEXTURE_SIZE_R9200;
            return;
        case GL_VIEWPORT:
            data[0] = ctx ? ctx->vp_x : 0;
            data[1] = ctx ? ctx->vp_y : 0;
            data[2] = ctx ? ctx->vp_w : 640;
            data[3] = ctx ? ctx->vp_h : 480;
            return;
        case GL_SCISSOR_BOX:
            data[0] = ctx ? ctx->scissor_x : 0;
            data[1] = ctx ? ctx->scissor_y : 0;
            data[2] = ctx ? ctx->scissor_w : 640;
            data[3] = ctx ? ctx->scissor_h : 480;
            return;
        case GL_MAX_VERTEX_ATTRIBS:
            *data = R9200_MAX_ATTRIBS;
            return;
        case GL_MAX_TEXTURE_IMAGE_UNITS:
        case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS:
            *data = R9200_MAX_TEX_UNITS;
            return;
        case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS:
            *data = R9200_MAX_TEX_UNITS * 2;
            return;
        case GL_MAX_UNIFORM_BUFFER_BINDINGS:
            *data = R9200_MAX_UBO_BINDINGS;
            return;
        case GL_MAX_VERTEX_UNIFORM_BLOCKS:
        case GL_MAX_FRAGMENT_UNIFORM_BLOCKS:
            *data = 12;
            return;
        case GL_MAX_COMBINED_UNIFORM_BLOCKS:
            *data = 24;
            return;
        case GL_MAX_UNIFORM_BLOCK_SIZE:
            *data = 16384;
            return;
        case GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT:
            *data = 256;
            return;
        case GL_MAX_VERTEX_UNIFORM_COMPONENTS:
        case GL_MAX_FRAGMENT_UNIFORM_COMPONENTS:
            *data = 1024;
            return;
        case GL_MAX_VERTEX_UNIFORM_VECTORS:
        case GL_MAX_FRAGMENT_UNIFORM_VECTORS:
            *data = 256;
            return;
        case GL_MAX_VARYING_COMPONENTS:
            *data = 60;
            return;
        case GL_MAX_VARYING_VECTORS:
            *data = 15;
            return;
        case GL_MAX_VERTEX_OUTPUT_COMPONENTS:
        case GL_MAX_FRAGMENT_INPUT_COMPONENTS:
            *data = 64;
            return;
        case GL_MAX_COLOR_ATTACHMENTS:
        case GL_MAX_DRAW_BUFFERS:
            *data = R9200_MAX_COLOR_ATTACH;
            return;
        case GL_MAX_SAMPLES:
            *data = 0;
            return;
        case GL_MAX_ELEMENTS_VERTICES:
        case GL_MAX_ELEMENTS_INDICES:
            *data = 65536;
            return;
        case GL_MAX_ELEMENT_INDEX:
            *data = 0x7FFFFFFF;
            return;
        case GL_MAX_TEXTURE_LOD_BIAS:
            *data = 4;
            return;
        case GL_MIN_PROGRAM_TEXEL_OFFSET:
            *data = -8;
            return;
        case GL_MAX_PROGRAM_TEXEL_OFFSET:
            *data = 7;
            return;
        case GL_SUBPIXEL_BITS:
            *data = 4;
            return;
        case GL_RED_BITS:
        case GL_GREEN_BITS:
        case GL_BLUE_BITS:
        case GL_ALPHA_BITS:
            *data = 8;
            return;
        case GL_DEPTH_BITS:
            *data = 24;
            return;
        case GL_STENCIL_BITS:
            *data = 8;
            return;
        case GL_ACTIVE_TEXTURE:
            *data = GL_TEXTURE0 + (ctx ? (GLint)ctx->active_tex_unit : 0);
            return;
        case GL_CURRENT_PROGRAM:
            *data = ctx ? (GLint)ctx->bound_program : 0;
            return;
        case GL_ARRAY_BUFFER_BINDING:
            *data = ctx ? (GLint)ctx->bound_array_buf : 0;
            return;
        case GL_ELEMENT_ARRAY_BUFFER_BINDING: {
            R9200VAO *vao = ctx ? r9200_find_vao(ctx, ctx->bound_vao) : NULL;
            *data = vao ? (GLint)vao->element_buffer : (ctx ? (GLint)ctx->bound_element_buf : 0);
            return;
        }
        case GL_VERTEX_ARRAY_BINDING:
            *data = ctx ? (GLint)ctx->bound_vao : 0;
            return;
        case GL_DRAW_FRAMEBUFFER_BINDING:
            *data = ctx ? (GLint)ctx->bound_draw_fbo : 0;
            return;
        case GL_READ_FRAMEBUFFER_BINDING:
            *data = ctx ? (GLint)ctx->bound_read_fbo : 0;
            return;
        case GL_RENDERBUFFER_BINDING:
            *data = ctx ? (GLint)ctx->bound_rbo : 0;
            return;
        case GL_TEXTURE_BINDING_2D:
            *data = ctx ? (GLint)ctx->bound_tex_2d[ctx->active_tex_unit] : 0;
            return;
        case GL_UNPACK_ALIGNMENT:
            *data = ctx ? ctx->unpack_alignment : 4;
            return;
        case GL_UNPACK_ROW_LENGTH:
            *data = ctx ? ctx->unpack_row_length : 0;
            return;
        case GL_PACK_ALIGNMENT:
            *data = ctx ? ctx->pack_alignment : 4;
            return;
        case GL_PACK_ROW_LENGTH:
            *data = ctx ? ctx->pack_row_length : 0;
            return;
        case GL_NUM_COMPRESSED_TEXTURE_FORMATS:
            *data = 0;
            return;
        case GL_NUM_PROGRAM_BINARY_FORMATS:
        case GL_NUM_SHADER_BINARY_FORMATS:
            *data = 0;
            return;
        case GL_MAX_COMBINED_VERTEX_UNIFORM_COMPONENTS:
        case GL_MAX_COMBINED_FRAGMENT_UNIFORM_COMPONENTS:
            *data = 50000;
            return;
        default:
            *data = 0;
            return;
    }
}

void r9200_glGetIntegeri_v(GLenum target, GLuint index, GLint *data)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!data) return;
    if (target == GL_UNIFORM_BUFFER_BINDING && ctx && index < R9200_MAX_UBO_BINDINGS) {
        *data = (GLint)ctx->ubo_bindings[index].buffer_id;
        return;
    }
    *data = 0;
}

void r9200_glGetInteger64v(GLenum pname, GLint64 *data)
{
    GLint v = 0;
    if (!data) return;
    if (pname == GL_MAX_ELEMENT_INDEX) {
        *data = 0xFFFFFFFFLL;
        return;
    }
    if (pname == GL_MAX_COMBINED_VERTEX_UNIFORM_COMPONENTS ||
        pname == GL_MAX_COMBINED_FRAGMENT_UNIFORM_COMPONENTS) {
        *data = 50000LL;
        return;
    }
    if (pname == GL_MAX_SERVER_WAIT_TIMEOUT) {
        *data = 1000000000LL;
        return;
    }
    r9200_glGetIntegerv(pname, &v);
    *data = (GLint64)v;
}

void r9200_glGetInteger64i_v(GLenum target, GLuint index, GLint64 *data)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!data) return;
    if (ctx && index < R9200_MAX_UBO_BINDINGS) {
        if (target == GL_UNIFORM_BUFFER_START) {
            *data = (GLint64)ctx->ubo_bindings[index].offset;
            return;
        }
        if (target == GL_UNIFORM_BUFFER_SIZE) {
            *data = (GLint64)ctx->ubo_bindings[index].size;
            return;
        }
    }
    *data = 0;
}

void r9200_glGetFloatv(GLenum pname, GLfloat *data)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!data) return;
    switch (pname) {
        case GL_ALIASED_LINE_WIDTH_RANGE:
        case GL_ALIASED_POINT_SIZE_RANGE:
            data[0] = 1.0f; data[1] = 64.0f;
            return;
        case GL_DEPTH_RANGE:
            data[0] = ctx ? ctx->depth_near : 0.0f;
            data[1] = ctx ? ctx->depth_far  : 1.0f;
            return;
        case GL_COLOR_CLEAR_VALUE:
            data[0] = ctx ? ctx->clear_r : 0.0f;
            data[1] = ctx ? ctx->clear_g : 0.0f;
            data[2] = ctx ? ctx->clear_b : 0.0f;
            data[3] = ctx ? ctx->clear_a : 0.0f;
            return;
        case GL_MAX_TEXTURE_LOD_BIAS:
            *data = 4.0f;
            return;
        case GL_MODELVIEW_MATRIX:
            if (ctx) r9200_memcpy(data, ctx->mv_stack[ctx->mv_top], 16 * sizeof(float));
            return;
        case GL_PROJECTION_MATRIX:
            if (ctx) r9200_memcpy(data, ctx->proj_stack[ctx->proj_top], 16 * sizeof(float));
            return;
        default: {
            GLint iv = 0;
            r9200_glGetIntegerv(pname, &iv);
            *data = (GLfloat)iv;
            return;
        }
    }
}

void r9200_glGetBooleanv(GLenum pname, GLboolean *data)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!data) return;
    switch (pname) {
        case GL_COLOR_WRITEMASK:
            data[0] = ctx ? ctx->color_mask[0] : GL_TRUE;
            data[1] = ctx ? ctx->color_mask[1] : GL_TRUE;
            data[2] = ctx ? ctx->color_mask[2] : GL_TRUE;
            data[3] = ctx ? ctx->color_mask[3] : GL_TRUE;
            return;
        case GL_DEPTH_WRITEMASK:
            *data = ctx ? ctx->depth_mask : GL_TRUE;
            return;
        case GL_SHADER_COMPILER:
            *data = GL_TRUE;
            return;
        default: {
            GLint iv = 0;
            r9200_glGetIntegerv(pname, &iv);
            *data = iv ? GL_TRUE : GL_FALSE;
            return;
        }
    }
}

void r9200_glGetBooleani_v(GLenum target, GLuint index, GLboolean *data)
{
    (void)index;
    r9200_glGetBooleanv(target, data);
}

void r9200_glGetInternalformativ(GLenum target, GLenum internalformat, GLenum pname,
                                 GLsizei count, GLint *params)
{
    (void)target; (void)internalformat;
    if (!params || count <= 0) return;
    if (pname == GL_NUM_SAMPLE_COUNTS) {
        params[0] = 0;
    } else if (pname == GL_SAMPLES) {
        params[0] = 1;
    } else {
        params[0] = 0;
    }
}

/* --------------------------------------------------------------------------
 * Enable / Disable
 * -------------------------------------------------------------------------- */

static void set_cap(MesaContext ctx, GLenum cap, GLboolean val)
{
    if (!ctx) return;
    switch (cap) {
        case GL_BLEND:              ctx->blend_enabled = val; break;
        case GL_SCISSOR_TEST:       ctx->scissor_enabled = val; break;
        case GL_DEPTH_TEST:         ctx->depth_test = val; break;
        case GL_STENCIL_TEST:       ctx->stencil_test = val; break;
        case GL_CULL_FACE:          ctx->cull_face = val; break;
        case GL_DITHER:             ctx->dither = val; break;
        case GL_POLYGON_OFFSET_FILL:ctx->polygon_offset_fill = val; break;
        case GL_FRAMEBUFFER_SRGB:   ctx->framebuffer_srgb = val; break;
        case GL_PRIMITIVE_RESTART_FIXED_INDEX: ctx->primitive_restart_fixed = val; break;
        case GL_RASTERIZER_DISCARD: ctx->rasterizer_discard = val; break;
        case GL_TEXTURE_2D:         ctx->ff_tex2d_enabled = val; break;
        case GL_ALPHA_TEST:         ctx->ff_alpha_test = val; break;
        default: break;
    }
}

void r9200_glEnable(GLenum cap)  { set_cap(r9200_get_current_ctx(), cap, GL_TRUE); }
void r9200_glDisable(GLenum cap) { set_cap(r9200_get_current_ctx(), cap, GL_FALSE); }

void r9200_glEnablei(GLenum target, GLuint index)
{
    if (index == 0) set_cap(r9200_get_current_ctx(), target, GL_TRUE);
}

void r9200_glDisablei(GLenum target, GLuint index)
{
    if (index == 0) set_cap(r9200_get_current_ctx(), target, GL_FALSE);
}

GLboolean r9200_glIsEnabled(GLenum cap)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return GL_FALSE;
    switch (cap) {
        case GL_BLEND:              return ctx->blend_enabled;
        case GL_SCISSOR_TEST:       return ctx->scissor_enabled;
        case GL_DEPTH_TEST:         return ctx->depth_test;
        case GL_STENCIL_TEST:       return ctx->stencil_test;
        case GL_CULL_FACE:          return ctx->cull_face;
        case GL_DITHER:             return ctx->dither;
        case GL_POLYGON_OFFSET_FILL:return ctx->polygon_offset_fill;
        case GL_FRAMEBUFFER_SRGB:   return ctx->framebuffer_srgb;
        case GL_TEXTURE_2D:         return ctx->ff_tex2d_enabled;
        case GL_ALPHA_TEST:         return ctx->ff_alpha_test;
        default:                    return GL_FALSE;
    }
}

GLboolean r9200_glIsEnabledi(GLenum target, GLuint index)
{
    return (index == 0) ? r9200_glIsEnabled(target) : GL_FALSE;
}

/* --------------------------------------------------------------------------
 * Viewport, Scissor, Blend, Depth, Cull, Mask, PixelStore
 * -------------------------------------------------------------------------- */

void r9200_glViewport(GLint x, GLint y, GLsizei width, GLsizei height)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (width < 0 || height < 0) { r9200_set_error(ctx, GL_INVALID_VALUE); return; }
    ctx->vp_x = x; ctx->vp_y = y; ctx->vp_w = width; ctx->vp_h = height;
    ctx->vp_initialized = 1;
}

void r9200_glScissor(GLint x, GLint y, GLsizei width, GLsizei height)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (width < 0 || height < 0) { r9200_set_error(ctx, GL_INVALID_VALUE); return; }
    ctx->scissor_x = x; ctx->scissor_y = y;
    ctx->scissor_w = width; ctx->scissor_h = height;
}

void r9200_glDepthRangef(GLfloat n, GLfloat f)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->depth_near = r9200_clampf(n, 0.0f, 1.0f);
    ctx->depth_far  = r9200_clampf(f, 0.0f, 1.0f);
}

void r9200_glDepthRange(GLdouble n, GLdouble f)
{
    r9200_glDepthRangef((GLfloat)n, (GLfloat)f);
}

void r9200_glBlendFunc(GLenum sfactor, GLenum dfactor)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->blend_src_rgb = ctx->blend_src_alpha = sfactor;
    ctx->blend_dst_rgb = ctx->blend_dst_alpha = dfactor;
}

void r9200_glBlendFuncSeparate(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->blend_src_rgb   = srcRGB;
    ctx->blend_dst_rgb   = dstRGB;
    ctx->blend_src_alpha = srcAlpha;
    ctx->blend_dst_alpha = dstAlpha;
}

void r9200_glBlendFunci(GLuint buf, GLenum src, GLenum dst)
{
    if (buf == 0) r9200_glBlendFunc(src, dst);
}

void r9200_glBlendFuncSeparatei(GLuint buf, GLenum srcRGB, GLenum dstRGB,
                                GLenum srcAlpha, GLenum dstAlpha)
{
    if (buf == 0) r9200_glBlendFuncSeparate(srcRGB, dstRGB, srcAlpha, dstAlpha);
}

void r9200_glBlendEquation(GLenum mode)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->blend_eq_rgb = ctx->blend_eq_alpha = mode;
}

void r9200_glBlendEquationSeparate(GLenum modeRGB, GLenum modeAlpha)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->blend_eq_rgb   = modeRGB;
    ctx->blend_eq_alpha = modeAlpha;
}

void r9200_glBlendEquationi(GLuint buf, GLenum mode)
{
    if (buf == 0) r9200_glBlendEquation(mode);
}

void r9200_glBlendEquationSeparatei(GLuint buf, GLenum modeRGB, GLenum modeAlpha)
{
    if (buf == 0) r9200_glBlendEquationSeparate(modeRGB, modeAlpha);
}

void r9200_glBlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->blend_color[0] = r; ctx->blend_color[1] = g;
    ctx->blend_color[2] = b; ctx->blend_color[3] = a;
}

void r9200_glDepthFunc(GLenum func)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->depth_func = func;
}

void r9200_glDepthMask(GLboolean flag)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->depth_mask = flag ? GL_TRUE : GL_FALSE;
}

void r9200_glCullFace(GLenum mode)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->cull_mode = mode;
}

void r9200_glFrontFace(GLenum mode)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->front_face = mode;
}

void r9200_glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->color_mask[0] = r ? GL_TRUE : GL_FALSE;
    ctx->color_mask[1] = g ? GL_TRUE : GL_FALSE;
    ctx->color_mask[2] = b ? GL_TRUE : GL_FALSE;
    ctx->color_mask[3] = a ? GL_TRUE : GL_FALSE;
}

void r9200_glColorMaski(GLuint index, GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    if (index == 0) r9200_glColorMask(r, g, b, a);
}

void r9200_glAlphaFunc(GLenum func, GLfloat ref)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->ff_alpha_func = func;
    ctx->ff_alpha_ref  = ref;
}

void r9200_glPolygonOffset(GLfloat factor, GLfloat units)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->polygon_offset_factor = factor;
    ctx->polygon_offset_units  = units;
}

void r9200_glPixelStorei(GLenum pname, GLint param)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    switch (pname) {
        case GL_UNPACK_ALIGNMENT:   ctx->unpack_alignment   = param; break;
        case GL_UNPACK_ROW_LENGTH:  ctx->unpack_row_length  = param; break;
        case GL_UNPACK_SKIP_ROWS:   ctx->unpack_skip_rows   = param; break;
        case GL_UNPACK_SKIP_PIXELS: ctx->unpack_skip_pixels = param; break;
        case GL_PACK_ALIGNMENT:     ctx->pack_alignment     = param; break;
        case GL_PACK_ROW_LENGTH:    ctx->pack_row_length    = param; break;
        case GL_PACK_SKIP_ROWS:     ctx->pack_skip_rows     = param; break;
        case GL_PACK_SKIP_PIXELS:   ctx->pack_skip_pixels   = param; break;
        default: break;
    }
}

/* --------------------------------------------------------------------------
 * Clear operations
 * -------------------------------------------------------------------------- */

void r9200_glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->clear_r = r; ctx->clear_g = g; ctx->clear_b = b; ctx->clear_a = a;
}

void r9200_glClearDepthf(GLfloat d)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->clear_depth = r9200_clampf(d, 0.0f, 1.0f);
}

void r9200_glClearDepth(GLdouble d)
{
    r9200_glClearDepthf((GLfloat)d);
}

void r9200_glClearStencil(GLint s)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->clear_stencil = s;
}

void r9200_glClear(GLbitfield mask)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200RenderTarget rt;
    if (!ctx) return;
    if (!r9200_get_render_target(ctx, ctx->bound_draw_fbo, &rt))
        return;

    if (rt.is_default_fbo && rt.drawable && !r9200_force_sw) {
        if (r9200_w3d_clear(ctx, rt.drawable, mask))
            return;
        /* R300: colour and depth on the GPU, what is left (stencil, or depth
           without a GPU Z buffer) on the CPU */
        GLbitfield left = 0;
        if (rt.drawable->r300_active && r9200_r300_clear(ctx, rt.drawable, mask, &left)) {
            if (left) {
                r9200_w3d_sync_to_cpu(rt.drawable);
                r9200_sw_clear(ctx, &rt, left);
            }
            return;
        }
    }
    if (rt.is_default_fbo && rt.drawable)
        r9200_w3d_sync_to_cpu(rt.drawable);
    r9200_sw_clear(ctx, &rt, mask);
}

void r9200_glClearBufferfv(GLenum buffer, GLint drawbuffer, const GLfloat *value)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !value) return;
    if (buffer == GL_COLOR && drawbuffer == 0) {
        GLfloat sr = ctx->clear_r, sg = ctx->clear_g, sb = ctx->clear_b, sa = ctx->clear_a;
        ctx->clear_r = value[0]; ctx->clear_g = value[1];
        ctx->clear_b = value[2]; ctx->clear_a = value[3];
        r9200_glClear(GL_COLOR_BUFFER_BIT);
        ctx->clear_r = sr; ctx->clear_g = sg; ctx->clear_b = sb; ctx->clear_a = sa;
    } else if (buffer == GL_DEPTH) {
        GLfloat sd = ctx->clear_depth;
        ctx->clear_depth = value[0];
        r9200_glClear(GL_DEPTH_BUFFER_BIT);
        ctx->clear_depth = sd;
    }
}

void r9200_glClearBufferfi(GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil)
{
    MesaContext ctx = r9200_get_current_ctx();
    (void)buffer; (void)drawbuffer;
    if (!ctx) return;
    GLfloat sd = ctx->clear_depth;
    GLint   ss = ctx->clear_stencil;
    ctx->clear_depth   = depth;
    ctx->clear_stencil = stencil;
    r9200_glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    ctx->clear_depth   = sd;
    ctx->clear_stencil = ss;
}

void r9200_glClearBufferiv(GLenum buffer, GLint drawbuffer, const GLint *value)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !value) return;
    if (buffer == GL_STENCIL) {
        GLint ss = ctx->clear_stencil;
        ctx->clear_stencil = value[0];
        r9200_glClear(GL_STENCIL_BUFFER_BIT);
        ctx->clear_stencil = ss;
    } else if (buffer == GL_COLOR && drawbuffer == 0) {
        GLfloat fv[4] = {
            (GLfloat)value[0], (GLfloat)value[1], (GLfloat)value[2], (GLfloat)value[3]
        };
        r9200_glClearBufferfv(GL_COLOR, 0, fv);
    }
}

void r9200_glClearBufferuiv(GLenum buffer, GLint drawbuffer, const GLuint *value)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !value) return;
    if (buffer == GL_COLOR && drawbuffer == 0) {
        GLfloat fv[4] = {
            (GLfloat)value[0], (GLfloat)value[1], (GLfloat)value[2], (GLfloat)value[3]
        };
        r9200_glClearBufferfv(GL_COLOR, 0, fv);
    }
}

/* --------------------------------------------------------------------------
 * Sync, Flush, Finish, Invalidate, DrawBuffers, Queries
 * -------------------------------------------------------------------------- */

void r9200_glFlush(void)  {}
void r9200_glFinish(void) {}
void r9200_glHint(GLenum target, GLenum mode) { (void)target; (void)mode; }
void r9200_glLineWidth(GLfloat width) { (void)width; }

GLsync r9200_glFenceSync(GLenum condition, GLbitfield flags)
{
    (void)condition; (void)flags;
    return (GLsync)(uintptr_t)0x53594E43u; /* Always immediately signaled */
}

void r9200_glDeleteSync(GLsync sync) { (void)sync; }

GLenum r9200_glClientWaitSync(GLsync sync, GLbitfield flags, GLuint64 timeout)
{
    (void)sync; (void)flags; (void)timeout;
    return GL_ALREADY_SIGNALED;
}

void r9200_glWaitSync(GLsync sync, GLbitfield flags, GLuint64 timeout)
{
    (void)sync; (void)flags; (void)timeout;
}

void r9200_glGetSynciv(GLsync sync, GLenum pname, GLsizei count, GLsizei *length, GLint *values)
{
    (void)sync;
    if (length) *length = (count > 0) ? 1 : 0;
    if (!values || count <= 0) return;
    if (pname == GL_SYNC_STATUS) *values = GL_SIGNALED;
    else *values = 0;
}

void r9200_glInvalidateFramebuffer(GLenum target, GLsizei numAttachments, const GLenum *attachments)
{
    (void)target; (void)numAttachments; (void)attachments;
}

void r9200_glInvalidateSubFramebuffer(GLenum target, GLsizei numAttachments,
                                      const GLenum *attachments,
                                      GLint x, GLint y, GLsizei width, GLsizei height)
{
    (void)target; (void)numAttachments; (void)attachments;
    (void)x; (void)y; (void)width; (void)height;
}

void r9200_glDrawBuffer(GLenum buf)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200FBO *fbo = ctx ? r9200_find_fbo(ctx, ctx->bound_draw_fbo) : NULL;
    if (fbo) { fbo->draw_buffers[0] = buf; fbo->num_draw_buffers = 1; }
}

void r9200_glDrawBuffers(GLsizei n, const GLenum *bufs)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200FBO *fbo = ctx ? r9200_find_fbo(ctx, ctx->bound_draw_fbo) : NULL;
    if (fbo && bufs && n > 0) {
        int c = n > R9200_MAX_COLOR_ATTACH ? R9200_MAX_COLOR_ATTACH : (int)n;
        for (int i = 0; i < c; i++) fbo->draw_buffers[i] = bufs[i];
        fbo->num_draw_buffers = c;
    }
}

void r9200_glReadBuffer(GLenum src)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200FBO *fbo = ctx ? r9200_find_fbo(ctx, ctx->bound_read_fbo) : NULL;
    if (fbo) fbo->read_buffer = src;
}
