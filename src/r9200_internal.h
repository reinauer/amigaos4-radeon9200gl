/* SPDX-License-Identifier: MIT */
#ifndef R9200_INTERNAL_H
#define R9200_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __amigaos4__
#include <exec/types.h>
#include <exec/exec.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <utility/tagitem.h>
#include <warp3d/warp3d.h>
#include <mesa/mesa_defs.h>
#include <GL/gl.h>
#include <GL/glext.h>
#else
/* Host build typedefs for unit testing */
#include <GL/gl.h>
#include <GL/glext.h>
typedef uint32_t uint32;
typedef int32_t  int32;
typedef uint16_t uint16;
typedef uint8_t  uint8;
typedef int      BOOL;
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
struct Window;
struct BitMap;
struct TagItem { uint32 ti_Tag; uint32 ti_Data; };
typedef struct MesaContextImpl  *MesaContext;
typedef struct MesaDrawableImpl *MesaDrawable;
typedef void (*MesaGLProc)(void);
typedef enum MesaStatus {
    MESA_STATUS_OK = 0,
    MESA_STATUS_BAD_ARGUMENT,
    MESA_STATUS_NO_MEMORY,
    MESA_STATUS_INVALID_STATE,
    MESA_STATUS_BUSY,
    MESA_STATUS_UNSUPPORTED,
    MESA_STATUS_NATIVE_QUERY_FAILED,
    MESA_STATUS_SCREEN_UNAVAILABLE,
    MESA_STATUS_SCREEN_MISMATCH,
    MESA_STATUS_CONTEXT_FAILED,
    MESA_STATUS_MAKE_CURRENT_FAILED,
    MESA_STATUS_DRAWABLE_CHANGED,
    MESA_STATUS_RESOURCE_FAILED,
    MESA_STATUS_GPU_FAILED,
    MESA_STATUS_PRESENT_FAILED
} MesaStatus;
typedef enum MesaAPI { MESA_API_GLES2 = 1, MESA_API_OPENGL = 2 } MesaAPI;
typedef enum MesaProfile { MESA_PROFILE_ES = 1, MESA_PROFILE_CORE, MESA_PROFILE_COMPATIBILITY } MesaProfile;
#endif

#ifndef MESA_GLCLAMPX_DEFINED
typedef GLfixed GLclampx;
#define MESA_GLCLAMPX_DEFINED 1
#endif

/* GLES 3.0 constants that may not appear in desktop GL/gl.h */
#ifndef GL_UNIFORM_BUFFER
#define GL_UNIFORM_BUFFER                 0x8A11
#endif
#ifndef GL_UNIFORM_BUFFER_BINDING
#define GL_UNIFORM_BUFFER_BINDING         0x8A28
#endif
#ifndef GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT
#define GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT 0x8A34
#endif
#ifndef GL_COPY_READ_BUFFER
#define GL_COPY_READ_BUFFER               0x8F36
#endif
#ifndef GL_COPY_WRITE_BUFFER
#define GL_COPY_WRITE_BUFFER              0x8F37
#endif
#ifndef GL_PIXEL_PACK_BUFFER
#define GL_PIXEL_PACK_BUFFER              0x88EB
#endif
#ifndef GL_PIXEL_UNPACK_BUFFER
#define GL_PIXEL_UNPACK_BUFFER            0x88EC
#endif
#ifndef GL_SRGB8_ALPHA8
#define GL_SRGB8_ALPHA8                   0x8C43
#endif
#ifndef GL_RGBA8
#define GL_RGBA8                          0x8058
#endif
#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT                       0x80E1
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER               0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER               0x8CA9
#endif
#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB               0x8DB9
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT                     0x140B
#endif
#ifndef GL_R8
#define GL_R8                             0x8229
#endif
#ifndef GL_RG8
#define GL_RG8                            0x822B
#endif
#ifndef GL_RG
#define GL_RG                             0x8227
#endif
#ifndef GL_RED
#define GL_RED                            0x1903
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8               0x88F0
#endif
#ifndef GL_DEPTH_STENCIL_ATTACHMENT
#define GL_DEPTH_STENCIL_ATTACHMENT       0x821A
#endif
#ifndef GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS
#define GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS 0x8B4D
#endif
#ifndef GL_MAX_TEXTURE_IMAGE_UNITS
#define GL_MAX_TEXTURE_IMAGE_UNITS        0x8872
#endif
#ifndef GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS
#define GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS 0x8B4C
#endif
#ifndef GL_MAX_VERTEX_ATTRIBS
#define GL_MAX_VERTEX_ATTRIBS             0x8869
#endif
#ifndef GL_MAX_UNIFORM_BUFFER_BINDINGS
#define GL_MAX_UNIFORM_BUFFER_BINDINGS    0x8A2F
#endif
#ifndef GL_MAX_UNIFORM_BLOCK_SIZE
#define GL_MAX_UNIFORM_BLOCK_SIZE         0x8A30
#endif
#ifndef GL_MAX_VERTEX_UNIFORM_BLOCKS
#define GL_MAX_VERTEX_UNIFORM_BLOCKS      0x8A2B
#endif
#ifndef GL_MAX_FRAGMENT_UNIFORM_BLOCKS
#define GL_MAX_FRAGMENT_UNIFORM_BLOCKS    0x8A2D
#endif
#ifndef GL_MAX_COMBINED_UNIFORM_BLOCKS
#define GL_MAX_COMBINED_UNIFORM_BLOCKS    0x8A2E
#endif
#ifndef GL_MAX_COLOR_ATTACHMENTS
#define GL_MAX_COLOR_ATTACHMENTS          0x8CDF
#endif
#ifndef GL_MAX_DRAW_BUFFERS
#define GL_MAX_DRAW_BUFFERS               0x8824
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES                    0x8D57
#endif
#ifndef GL_MAX_3D_TEXTURE_SIZE
#define GL_MAX_3D_TEXTURE_SIZE            0x8073
#endif
#ifndef GL_MAX_ARRAY_TEXTURE_LAYERS
#define GL_MAX_ARRAY_TEXTURE_LAYERS       0x88FF
#endif
#ifndef GL_MAX_CUBE_MAP_TEXTURE_SIZE
#define GL_MAX_CUBE_MAP_TEXTURE_SIZE      0x851C
#endif
#ifndef GL_MAX_RENDERBUFFER_SIZE
#define GL_MAX_RENDERBUFFER_SIZE          0x84E8
#endif
#ifndef GL_NUM_EXTENSIONS
#define GL_NUM_EXTENSIONS                 0x821D
#endif
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION                  0x821B
#endif
#ifndef GL_MINOR_VERSION
#define GL_MINOR_VERSION                  0x821C
#endif
#ifndef GL_CONTEXT_FLAGS
#define GL_CONTEXT_FLAGS                  0x821E
#endif
#ifndef GL_CONTEXT_PROFILE_MASK
#define GL_CONTEXT_PROFILE_MASK           0x9126
#endif
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION       0x8B8C
#endif
#ifndef GL_UNPACK_ROW_LENGTH
#define GL_UNPACK_ROW_LENGTH              0x0CF2
#endif
#ifndef GL_UNPACK_SKIP_ROWS
#define GL_UNPACK_SKIP_ROWS               0x0CF3
#endif
#ifndef GL_UNPACK_SKIP_PIXELS
#define GL_UNPACK_SKIP_PIXELS             0x0CF4
#endif
#ifndef GL_UNPACK_ALIGNMENT
#define GL_UNPACK_ALIGNMENT               0x0CF5
#endif
#ifndef GL_PACK_ROW_LENGTH
#define GL_PACK_ROW_LENGTH                0x0D02
#endif
#ifndef GL_PACK_SKIP_ROWS
#define GL_PACK_SKIP_ROWS                 0x0D03
#endif
#ifndef GL_PACK_SKIP_PIXELS
#define GL_PACK_SKIP_PIXELS               0x0D04
#endif
#ifndef GL_PACK_ALIGNMENT
#define GL_PACK_ALIGNMENT                 0x0D05
#endif
#ifndef GL_PRIMITIVE_RESTART_FIXED_INDEX
#define GL_PRIMITIVE_RESTART_FIXED_INDEX  0x8D69
#endif
#ifndef GL_RASTERIZER_DISCARD
#define GL_RASTERIZER_DISCARD             0x8C89
#endif
#ifndef GL_INVALID_INDEX
#define GL_INVALID_INDEX                  0xFFFFFFFFu
#endif
#ifndef GL_ALREADY_SIGNALED
#define GL_ALREADY_SIGNALED               0x911A
#endif
#ifndef GL_CONDITION_SATISFIED
#define GL_CONDITION_SATISFIED            0x911C
#endif
#ifndef GL_SIGNALED
#define GL_SIGNALED                       0x9119
#endif
#ifndef GL_SYNC_STATUS
#define GL_SYNC_STATUS                    0x9114
#endif
#ifndef GL_TEXTURE_2D_ARRAY
#define GL_TEXTURE_2D_ARRAY               0x8C1A
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL              0x813D
#endif
#ifndef GL_TEXTURE_BASE_LEVEL
#define GL_TEXTURE_BASE_LEVEL             0x813C
#endif
#ifndef GL_TEXTURE_SWIZZLE_R
#define GL_TEXTURE_SWIZZLE_R              0x8E42
#endif
#ifndef GL_TEXTURE_SWIZZLE_G
#define GL_TEXTURE_SWIZZLE_G              0x8E43
#endif
#ifndef GL_TEXTURE_SWIZZLE_B
#define GL_TEXTURE_SWIZZLE_B              0x8E44
#endif
#ifndef GL_TEXTURE_SWIZZLE_A
#define GL_TEXTURE_SWIZZLE_A              0x8E45
#endif
#ifndef GL_TEXTURE_COMPARE_MODE
#define GL_TEXTURE_COMPARE_MODE           0x884C
#endif
#ifndef GL_TEXTURE_COMPARE_FUNC
#define GL_TEXTURE_COMPARE_FUNC           0x884D
#endif
#ifndef GL_TEXTURE_MIN_LOD
#define GL_TEXTURE_MIN_LOD                0x813A
#endif
#ifndef GL_TEXTURE_MAX_LOD
#define GL_TEXTURE_MAX_LOD                0x813B
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE                  0x812F
#endif
#ifndef GL_MIRRORED_REPEAT
#define GL_MIRRORED_REPEAT                0x8370
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD                       0x8006
#endif
#ifndef GL_FUNC_SUBTRACT
#define GL_FUNC_SUBTRACT                  0x800A
#endif
#ifndef GL_FUNC_REVERSE_SUBTRACT
#define GL_FUNC_REVERSE_SUBTRACT          0x800B
#endif
#ifndef GL_MIN
#define GL_MIN                            0x8007
#endif
#ifndef GL_MAX
#define GL_MAX                            0x8008
#endif
#ifndef GL_ACTIVE_UNIFORM_BLOCKS
#define GL_ACTIVE_UNIFORM_BLOCKS          0x8A36
#endif
#ifndef GL_ACTIVE_UNIFORM_BLOCK_MAX_NAME_LENGTH
#define GL_ACTIVE_UNIFORM_BLOCK_MAX_NAME_LENGTH 0x8A35
#endif
#ifndef GL_UNIFORM_BLOCK_DATA_SIZE
#define GL_UNIFORM_BLOCK_DATA_SIZE        0x8A40
#endif
#ifndef GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS
#define GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS  0x8A42
#endif
#ifndef GL_UNIFORM_BLOCK_NAME_LENGTH
#define GL_UNIFORM_BLOCK_NAME_LENGTH      0x8A41
#endif
#ifndef GL_UNIFORM_BLOCK_BINDING
#define GL_UNIFORM_BLOCK_BINDING          0x8A3F
#endif
#ifndef GL_MAX_TEXTURE_SIZE_R9200
#define GL_MAX_TEXTURE_SIZE_R9200         2048
#endif

/* Limits */
#define R9200_MAX_ATTRIBS          16
#define R9200_MAX_TEX_UNITS        16
#define R9200_MAX_UBO_BINDINGS     16
#define R9200_MAX_COLOR_ATTACH     4
#define R9200_MAX_UNIFORMS         64
#define R9200_MAX_UBO_BLOCKS       16
#define R9200_MAX_MATRIX_STACK     32
#define R9200_MAX_OBJECTS          2048
#define R9200_MAX_IMM_VERTS        4096

/* --------------------------------------------------------------------------
 * Object structs
 * -------------------------------------------------------------------------- */

typedef struct R9200Buffer {
    GLuint   id;
    GLenum   target;
    GLenum   usage;
    uint8_t *data;
    size_t   size;
    int      mapped;
    size_t   map_offset;
    size_t   map_length;
    GLbitfield map_access;
} R9200Buffer;

typedef struct R9200Attrib {
    GLboolean enabled;
    GLint     size;
    GLenum    type;
    GLboolean normalized;
    GLboolean is_integer;
    GLsizei   stride;
    uintptr_t offset;       /* byte offset into VBO, or pointer if buffer==0 */
    GLuint    buffer_id;
    GLuint    divisor;
} R9200Attrib;

typedef struct R9200VAO {
    GLuint      id;
    R9200Attrib attribs[R9200_MAX_ATTRIBS];
    GLuint      element_buffer;
} R9200VAO;

typedef struct R9200Texture {
    GLuint   id;
    GLenum   target;
    GLenum   internal_format;
    int      is_srgb;
    int      width;
    int      height;
    int      depth;
    int      levels;
    uint8_t *rgba;          /* CPU shadow in tightly packed R,G,B,A bytes (row 0 = GL v=0) */

    /* Sampler defaults on texture object */
    GLenum   min_filter;
    GLenum   mag_filter;
    GLenum   wrap_s;
    GLenum   wrap_t;
    GLenum   wrap_r;
    GLenum   swizzle[4];

    /* Warp3D R200 hardware texture cache */
    int      w3d_dirty;
    int      w3d_pot_w;
    int      w3d_pot_h;
    uint8_t *w3d_padded;    /* POT-padded RGBA8/ARGB8888 buffer for W3D_AllocTexObj */
    void    *w3d_tex;       /* W3D_Texture * on AmigaOS 4 */
    void    *w3d_owner_ctx; /* W3D_Context * that owns w3d_tex */
    /* R300 backend: place in a drawable's texture heap (w3d_dirty doubles
       as its stale flag; only one of the two backends runs) */
    void    *r300_owner;    /* MesaDrawable whose heap holds it */
    uint32_t r300_gen;      /* heap generation it was uploaded in */
    uint32_t r300_off;      /* byte offset in the drawable's bitmap */
    uint32_t r300_pitch;    /* in texels */
    uint64_t last_use_seq;
} R9200Texture;

typedef struct R9200Sampler {
    GLuint id;
    GLenum min_filter;
    GLenum mag_filter;
    GLenum wrap_s;
    GLenum wrap_t;
    GLenum wrap_r;
} R9200Sampler;

typedef struct R9200Renderbuffer {
    GLuint   id;
    GLenum   internal_format;
    int      width;
    int      height;
    uint8_t *rgba;          /* color storage if color RBO */
    float   *depth;         /* depth storage if depth RBO */
} R9200Renderbuffer;

typedef struct R9200FBO {
    GLuint id;
    /* Color attachment 0..3 */
    GLenum color_type[R9200_MAX_COLOR_ATTACH]; /* GL_NONE, GL_TEXTURE, GL_RENDERBUFFER */
    GLuint color_obj[R9200_MAX_COLOR_ATTACH];
    GLint  color_level[R9200_MAX_COLOR_ATTACH];
    /* Depth/stencil attachment */
    GLenum depth_type;
    GLuint depth_obj;
    GLenum draw_buffers[R9200_MAX_COLOR_ATTACH];
    int    num_draw_buffers;
    GLenum read_buffer;
} R9200FBO;

/* Shader / Program reflection and classification */
typedef enum R9200PipelineKind {
    R9200_PIPE_UNKNOWN = 0,
    R9200_PIPE_FIXED,             /* Legacy OpenGL 1.x fixed function */
    R9200_PIPE_EGUI_GAMMA,        /* egui-wgpu vs_main + fs_main_gamma_framebuffer */
    R9200_PIPE_EGUI_LINEAR,       /* egui-wgpu vs_main + fs_main_linear_framebuffer */
    R9200_PIPE_WGPU_PRESENT,      /* wgpu fullscreen triangle present (no sRGB) */
    R9200_PIPE_WGPU_PRESENT_SRGB, /* wgpu fullscreen triangle present + linear_to_srgb */
    R9200_PIPE_SIMPLE_COLOR,      /* Generic pos + color (optional MVP uniform) */
    R9200_PIPE_SIMPLE_TEX,        /* Generic pos + uv + color + sampler2D (optional MVP) */
    R9200_PIPE_SOLID_COLOR        /* Constant uniform color */
} R9200PipelineKind;

typedef struct R9200UniformInfo {
    char   name[96];
    GLenum type;            /* GL_SAMPLER_2D, GL_FLOAT_MAT4, GL_FLOAT_VEC4, etc. */
    GLint  location;
    GLint  size;
    /* Current uniform value (up to mat4 = 16 floats or 16 ints) */
    union {
        float    f[16];
        int32_t  i[16];
        uint32_t u[16];
    } val;
} R9200UniformInfo;

typedef struct R9200UBOBlockInfo {
    char   name[96];
    GLuint binding;         /* assigned via glUniformBlockBinding */
    GLuint data_size;
} R9200UBOBlockInfo;

typedef struct R9200AttribInfo {
    char  name[64];
    GLint location;
    GLenum type;
} R9200AttribInfo;

typedef struct R9200Shader {
    GLuint id;
    GLenum type;            /* GL_VERTEX_SHADER or GL_FRAGMENT_SHADER */
    char  *source;
    int    compiled;
    char   info_log[256];
    int    deleted;
} R9200Shader;

typedef struct R9200Program {
    GLuint id;
    GLuint vs_id;
    GLuint fs_id;
    int    linked;
    int    deleted;
    char   info_log[256];

    R9200PipelineKind pipe_kind;
    int               has_mvp;
    GLint             mvp_loc;
    int               has_color_uni;
    GLint             color_uni_loc;
    int               has_screen_size_uni;
    GLint             screen_size_uni_loc;
    int               sampler_loc;       /* primary sampler2D uniform location (-1 if none) */
    int               ubo_locals_idx;    /* primary UBO index for egui r_locals (-1 if none) */
    int               flip_y_adjust;     /* detected naga gl_Position.y = -gl_Position.y */
    int               present_neg_uv;    /* detected wgpu uv = vec2(..., -pos.y*0.5 - 0.5) */

    /* Attribute locations */
    GLint             loc_pos;
    GLint             loc_uv;
    GLint             loc_color;
    int               color_is_u32;

    R9200UniformInfo  uniforms[R9200_MAX_UNIFORMS];
    int               num_uniforms;

    R9200UBOBlockInfo ubo_blocks[R9200_MAX_UBO_BLOCKS];
    int               num_ubo_blocks;

    R9200AttribInfo   attribs[R9200_MAX_ATTRIBS];
    int               num_attribs;
} R9200Program;

/* --------------------------------------------------------------------------
 * Drawable (Window or BitMap surface + Warp3D context + CPU shadow buffer)
 * -------------------------------------------------------------------------- */

struct MesaDrawableImpl {
    int            is_bitmap;
    struct Window *window;
    struct BitMap *user_bitmap;
    int            width;
    int            height;
    int            double_buffered;

    /* CPU backbuffer (RGBA8, row 0 = TOP of window for fast WritePixelArray/present) */
    uint8_t       *cpu_color;
    float         *cpu_depth;
    uint8_t       *cpu_stencil;
    int            cpu_dirty;   /* CPU backbuffer has newer pixels than W3D BitMap */
    int            hw_dirty;    /* W3D BitMap has newer pixels than CPU backbuffer */

    /* AmigaOS 4 Warp3D hardware surface */
#ifdef __amigaos4__
    struct BitMap *hw_bitmap;
    W3D_Context   *w3d_ctx;
    int            w3d_active;
    int            w3d_locked;
    int            w3d_has_z;   /* W3D_AllocZBuffer succeeded */
#endif
    /* R300 backend (r9200_r300.c): hw_bitmap holds the colour buffer and,
       below it, a texture heap */
    int            r300_active;
    int            r300_bpp;        /* 2 (RGB565) or 4 (ARGB8888) */
    int            r300_tex_ok;     /* byte order known: textures on the GPU */
    uint8_t        r300_perm[4];    /* CPU byte i -> texture component */
    uint32_t       r300_heap_off;   /* heap start, bytes into hw_bitmap */
    uint32_t       r300_heap_size;
    uint32_t       r300_heap_used;
    uint32_t       r300_heap_gen;
    /* 16-bit Z buffer between the colour buffer and the heap. The CPU's
       float depth buffer and it are each either current or stale */
    int            r300_z_ok;       /* GPU Z buffer usable */
    uint32_t       r300_z_off;      /* bytes into hw_bitmap, 2K aligned */
    uint32_t       r300_z_pitch;    /* in Z values, multiple of 16 */
    int            r300_z_gpu_valid;
    int            r300_z_cpu_valid;
    uint64_t       frame_count;
};

/* --------------------------------------------------------------------------
 * OpenGL Context
 * -------------------------------------------------------------------------- */

typedef struct R9200UBOBinding {
    GLuint    buffer_id;
    GLintptr  offset;
    GLsizeiptr size;
} R9200UBOBinding;

typedef struct R9200ImmVert {
    float x, y, z, w;
    float r, g, b, a;
    float u, v;
} R9200ImmVert;

struct MesaContextImpl {
    MesaAPI     api;
    MesaProfile profile;
    uint32_t    major_version;
    uint32_t    minor_version;

    MesaDrawable draw_surface;
    MesaDrawable read_surface;

    GLenum      last_error;

    /* Viewport & Scissor (OpenGL bottom-left coordinates) */
    GLint       vp_x, vp_y;
    GLsizei     vp_w, vp_h;
    int         vp_initialized;
    GLfloat     depth_near, depth_far;

    GLboolean   scissor_enabled;
    GLint       scissor_x, scissor_y;
    GLsizei     scissor_w, scissor_h;

    /* Clear state */
    GLfloat     clear_r, clear_g, clear_b, clear_a;
    GLfloat     clear_depth;
    GLint       clear_stencil;

    /* Blend state */
    GLboolean   blend_enabled;
    GLenum      blend_src_rgb, blend_dst_rgb;
    GLenum      blend_src_alpha, blend_dst_alpha;
    GLenum      blend_eq_rgb, blend_eq_alpha;
    GLfloat     blend_color[4];

    /* Depth, Stencil, Cull, ColorMask */
    GLboolean   depth_test;
    GLboolean   depth_mask;
    GLenum      depth_func;
    GLboolean   stencil_test;
    GLboolean   cull_face;
    GLenum      cull_mode;
    GLenum      front_face;
    GLboolean   color_mask[4];
    GLboolean   framebuffer_srgb;
    GLboolean   dither;
    GLboolean   polygon_offset_fill;
    GLfloat     polygon_offset_factor;
    GLfloat     polygon_offset_units;
    GLboolean   primitive_restart_fixed;
    GLboolean   rasterizer_discard;

    /* Pixel store */
    GLint       unpack_alignment;
    GLint       unpack_row_length;
    GLint       unpack_skip_rows;
    GLint       unpack_skip_pixels;
    GLint       pack_alignment;
    GLint       pack_row_length;
    GLint       pack_skip_rows;
    GLint       pack_skip_pixels;

    /* Active bindings */
    GLuint      active_tex_unit; /* 0..R9200_MAX_TEX_UNITS-1 */
    GLuint      bound_tex_2d[R9200_MAX_TEX_UNITS];
    GLuint      bound_tex_cube[R9200_MAX_TEX_UNITS];
    GLuint      bound_tex_3d[R9200_MAX_TEX_UNITS];
    GLuint      bound_tex_2d_array[R9200_MAX_TEX_UNITS];
    GLuint      bound_sampler[R9200_MAX_TEX_UNITS];

    GLuint      bound_array_buf;
    GLuint      bound_element_buf; /* fallback when VAO 0 */
    GLuint      bound_ubo_buf;
    GLuint      bound_copy_read_buf;
    GLuint      bound_copy_write_buf;
    GLuint      bound_pbo_pack;
    GLuint      bound_pbo_unpack;
    R9200UBOBinding ubo_bindings[R9200_MAX_UBO_BINDINGS];

    GLuint      bound_vao;
    GLuint      bound_draw_fbo;
    GLuint      bound_read_fbo;
    GLuint      bound_rbo;
    GLuint      bound_program;

    /* Default VAO 0 */
    R9200VAO    default_vao;

    /* Generic vertex attrib defaults */
    float       default_attrib[R9200_MAX_ATTRIBS][4];

    /* Object tables (1-based IDs; index 0 unused) */
    R9200Buffer       *buffers[R9200_MAX_OBJECTS];
    R9200VAO          *vaos[R9200_MAX_OBJECTS];
    R9200Texture      *textures[R9200_MAX_OBJECTS];
    R9200Sampler      *samplers[R9200_MAX_OBJECTS];
    R9200Renderbuffer *rbos[R9200_MAX_OBJECTS];
    R9200FBO          *fbos[R9200_MAX_OBJECTS];
    R9200Shader       *shaders[R9200_MAX_OBJECTS];
    R9200Program      *programs[R9200_MAX_OBJECTS];

    GLuint      next_buf_id;
    GLuint      next_vao_id;
    GLuint      next_tex_id;
    GLuint      next_samp_id;
    GLuint      next_rbo_id;
    GLuint      next_fbo_id;
    GLuint      next_shader_id;
    GLuint      next_prog_id;
    uint64_t    use_seq;

    /* Fixed-function OpenGL 1.x state */
    GLenum      matrix_mode;
    float       mv_stack[R9200_MAX_MATRIX_STACK][16];
    int         mv_top;
    float       proj_stack[R9200_MAX_MATRIX_STACK][16];
    int         proj_top;
    float       tex_stack[R9200_MAX_MATRIX_STACK][16];
    int         tex_top;
    GLboolean   ff_tex2d_enabled;
    GLboolean   ff_alpha_test;
    GLenum      ff_alpha_func;
    GLfloat     ff_alpha_ref;
    GLboolean   ff_vert_arr;
    GLboolean   ff_color_arr;
    GLboolean   ff_tex_arr;
    R9200Attrib ff_vert_ptr;
    R9200Attrib ff_color_ptr;
    R9200Attrib ff_tex_ptr;

    /* Immediate mode glBegin/glEnd scratch */
    int         in_begin;
    GLenum      begin_mode;
    float       cur_color[4];
    float       cur_tex[2];
    R9200ImmVert *imm_verts;
    int         imm_count;
    int         imm_cap;

    /* Scratch vertex buffers for draw conversion */
    float      *scratch_xyzw;
    float      *scratch_uv;
    uint8_t    *scratch_rgba;
    uint32_t   *scratch_idx;
    int         scratch_vcap;
    int         scratch_icap;

    /* Stats */
    uint64_t    hw_draws;
    uint64_t    sw_draws;
};

/* --------------------------------------------------------------------------
 * Render target descriptor (either default FBO 0 or an offscreen FBO texture)
 * -------------------------------------------------------------------------- */
typedef struct R9200RenderTarget {
    int       is_default_fbo;  /* 1 = window/bitmap backbuffer (y=0 top); 0 = FBO tex (y=0 bottom) */
    int       is_srgb;
    int       width;
    int       height;
    uint8_t  *rgba;
    float    *depth;
    R9200Texture *tex;         /* non-NULL when rendering into texture FBO */
    MesaDrawable  drawable;    /* non-NULL when default FBO */
} R9200RenderTarget;

/* Transformed vertex ready for Warp3D or CPU rasterizer */
typedef struct R9200DrawVert {
    float   x, y, z, inv_w; /* screen-space x,y (y=0 at target row 0), depth z in [0,1] */
    float   u, v;           /* texture coords */
    float   r, g, b, a;     /* linear/sRGB color in [0,1] */
} R9200DrawVert;

/* --------------------------------------------------------------------------
 * Internal module entry points
 * -------------------------------------------------------------------------- */

/* Context / current-context management (r9200_lib.c) */
MesaContext r9200_get_current_ctx(void);
void        r9200_set_error(MesaContext ctx, GLenum err);
void        r9200_drawable_sync_size(MesaDrawable d);
void        r9200_lock(void);
void        r9200_unlock(void);

/* Object lookups (r9200_gl_objects.c) */
R9200Buffer       *r9200_find_buffer(MesaContext ctx, GLuint id);
R9200VAO          *r9200_find_vao(MesaContext ctx, GLuint id);
R9200Texture      *r9200_find_texture(MesaContext ctx, GLuint id);
R9200Sampler      *r9200_find_sampler(MesaContext ctx, GLuint id);
R9200Renderbuffer *r9200_find_rbo(MesaContext ctx, GLuint id);
R9200FBO          *r9200_find_fbo(MesaContext ctx, GLuint id);
R9200Shader       *r9200_find_shader(MesaContext ctx, GLuint id);
R9200Program      *r9200_find_program(MesaContext ctx, GLuint id);
int                r9200_get_render_target(MesaContext ctx, GLuint fbo_id, R9200RenderTarget *out);
void               r9200_objects_destroy_all(MesaContext ctx);

/* Shader classification & uniform queries (r9200_shader.c) */
void r9200_shader_destroy_all(MesaContext ctx);

/* Fixed-function init (r9200_fixed.c) */
void r9200_fixed_init(MesaContext ctx);
void r9200_fixed_get_mvp(MesaContext ctx, float out_mvp[16]);

/* Warp3D R200 hardware backend (r9200_w3d.c) */
/* Which Radeon is in the machine (r9200_chip.c) */
typedef enum {
    R9200_FAMILY_NONE = 0,   /* no ATI display chip found (or host build) */
    R9200_FAMILY_R200,       /* W3D_R200.library: hardware path */
    R9200_FAMILY_R300,       /* no Warp3D driver: CPU path only */
    R9200_FAMILY_OTHER       /* ATI chip not in the table */
} R9200ChipFamily;

typedef struct R9200ChipInfo {
    uint16_t    devid;
    uint8_t     family;      /* R9200ChipFamily */
    const char *name;
    const char *codename;
} R9200ChipInfo;

extern const R9200ChipInfo *r9200_chip;
const R9200ChipInfo *r9200_chip_lookup(uint16_t devid);
void r9200_chip_set(uint16_t devid);
void r9200_chip_detect(void);
int  r9200_w3d_available(void);
const char *r9200_renderer_string(void);
const char *r9200_version_string(int desktop_gl);

int  r9200_w3d_global_init(void);
void r9200_w3d_global_shutdown(void);
int  r9200_w3d_drawable_init(MesaDrawable d);
void r9200_w3d_drawable_resize(MesaDrawable d, int w, int h);
void r9200_w3d_drawable_destroy(MesaDrawable d);
void r9200_w3d_tex_destroy(R9200Texture *tex);
int  r9200_w3d_clear(MesaContext ctx, MesaDrawable d, GLbitfield mask);
int  r9200_w3d_draw_tris(MesaContext ctx, MesaDrawable d,
                         R9200Texture *tex, R9200Sampler *samp,
                         const R9200DrawVert *verts, int num_verts,
                         const uint32_t *indices, int num_indices,
                         int is_indexed, int use_tex, int tex_replace_only);
void r9200_w3d_sync_to_cpu(MesaDrawable d);
void r9200_w3d_sync_from_cpu(MesaDrawable d);
int  r9200_w3d_present(MesaDrawable d);

/* Native R300 backend, Radeon 9500-9800 (r9200_r300.c) */
int  r9200_r300_global_init(void);
int  r9200_r300_available(void);
void r9200_r300_global_shutdown(void);
int  r9200_r300_drawable_init(MesaDrawable d);
void r9200_r300_drawable_destroy(MesaDrawable d);
void r9200_r300_drawable_resize(MesaDrawable d);
void r9200_r300_sync_from_cpu(MesaDrawable d);
void r9200_r300_sync_to_cpu(MesaDrawable d);
int  r9200_r300_present(MesaDrawable d);
int  r9200_r300_clear(MesaContext ctx, MesaDrawable d, GLbitfield mask, GLbitfield *left);
int  r9200_r300_draw_tris(MesaContext ctx, MesaDrawable d, R9200Texture *tex, R9200Sampler *samp,
                          const R9200DrawVert *verts, int num_verts,
                          const uint32_t *indices, int num_indices, int use_tex);

/* Software rasterizer fallback (r9200_swrast.c) */
void r9200_sw_clear(MesaContext ctx, R9200RenderTarget *rt, GLbitfield mask);
void r9200_sw_draw_tris(MesaContext ctx, R9200RenderTarget *rt,
                        R9200Texture *tex, R9200Sampler *samp,
                        const R9200DrawVert *verts, int num_verts,
                        const uint32_t *indices, int num_indices,
                        int is_indexed, int use_tex,
                        int conv_gamma_to_linear, int conv_linear_to_srgb);
void r9200_sw_present_blit(MesaContext ctx, R9200RenderTarget *rt,
                           R9200Texture *src_tex, int linear_to_srgb, int flip_y);
void r9200_sw_blit_fbo(R9200RenderTarget *src, R9200RenderTarget *dst,
                       int sx0, int sy0, int sx1, int sy1,
                       int dx0, int dy0, int dx1, int dy1, GLenum filter);

/* Internal draw helper (r9200_draw.c) */
void r9200_draw_fixed_verts(MesaContext ctx, GLenum mode, const R9200ImmVert *verts, int count);

#endif /* R9200_INTERNAL_H */
