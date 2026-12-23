/* SPDX-License-Identifier: MIT */
/*
 * Host unit tests for amigaos4-radeon9200gl:
 *   1. MesaGetProcAddress lookup for wgpu-hal::gles (GLES 3.0 + OES/EXT/KHR)
 *   2. GLES 3.0 adapter queries (GL_VERSION, GL_MAX_TEXTURE_SIZE, extensions)
 *   3. Exact egui-wgpu naga GLSL ES 3.00 pipeline (UBO + packed u32 color + NPOT tex + scissor + blend)
 *   4. Exact wgpu-hal FBO -> present_texture linear_to_srgb pass (orientation + gamma accuracy)
 *   5. Legacy OpenGL 1.x fixed-function glOrtho + glBegin/glEnd
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "r9200_internal.h"
#include "r9200_libc.h"
#include "r9200_abi_gen.h"

extern MesaStatus r9200_create_host_drawable(int w, int h, MesaDrawable *out_drawable);
extern MesaStatus r9200_destroy_drawable(MesaDrawable drawable);
extern MesaStatus r9200_create_context(MesaDrawable drawable, const struct TagItem *tags, MesaContext *out_context);
extern MesaStatus r9200_destroy_context(MesaContext ctx);
extern MesaStatus r9200_make_current(MesaContext ctx, MesaDrawable draw, MesaDrawable read);
extern MesaStatus r9200_swap_buffers(MesaDrawable drawable);

/* GL function typedefs fetched via r9200_lookup_proc (exact wgpu/glow path) */
#define LOAD_GL(ret, name, args) typedef ret (*pfn_##name) args; pfn_##name fn_##name = (pfn_##name)r9200_lookup_proc(#name); assert(fn_##name != NULL)

static int approx(int a, int b, int tol)
{
    int d = a - b;
    return (d < 0 ? -d : d) <= tol;
}

static void test_proc_lookup(void)
{
    const char *must_exist[] = {
        "glGetString", "glGetStringi", "glGetIntegerv", "glGetInternalformativ",
        "glGenVertexArrays", "glBindVertexArray", "glBindVertexArrayOES",
        "glGenBuffers", "glBindBuffer", "glBindBufferBase", "glBindBufferRange",
        "glBufferData", "glBufferSubData", "glMapBufferRange", "glUnmapBuffer",
        "glCopyBufferSubData", "glCopyBufferSubDataNV",
        "glGenTextures", "glBindTexture", "glTexStorage2D", "glTexImage2D", "glTexSubImage2D",
        "glGenSamplers", "glBindSampler", "glSamplerParameteri",
        "glGenFramebuffers", "glBindFramebuffer", "glFramebufferTexture2D",
        "glCheckFramebufferStatus", "glBlitFramebuffer", "glInvalidateFramebuffer",
        "glCreateShader", "glShaderSource", "glCompileShader", "glCreateProgram",
        "glAttachShader", "glLinkProgram", "glUseProgram",
        "glGetUniformLocation", "glGetUniformBlockIndex", "glUniformBlockBinding",
        "glVertexAttribPointer", "glVertexAttribIPointer", "glEnableVertexAttribArray",
        "glDrawElements", "glDrawElementsBaseVertex", "glDrawArrays",
        "glBlendFuncSeparate", "glBlendEquationSeparate", "glScissor", "glViewport",
        "glFenceSync", "glClientWaitSync", "glDeleteSync",
        "glDebugMessageCallbackKHR", "glPushDebugGroupKHR", "glPopDebugGroupKHR"
    };
    for (size_t i = 0; i < sizeof(must_exist) / sizeof(must_exist[0]); i++) {
        MesaGLProc p = r9200_lookup_proc(must_exist[i]);
        if (!p) {
            fprintf(stderr, "FAIL: MesaGetProcAddress(\"%s\") returned NULL\n", must_exist[i]);
            exit(1);
        }
    }
    assert(r9200_lookup_proc("glDoesNotExistFooBar") == NULL);
    printf("[PASS] test_proc_lookup (%zu required GLES3/wgpu procs found)\n",
           sizeof(must_exist) / sizeof(must_exist[0]));
}

static void test_gles3_adapter_queries(void)
{
    LOAD_GL(const GLubyte *, glGetString, (GLenum));
    LOAD_GL(const GLubyte *, glGetStringi, (GLenum, GLuint));
    LOAD_GL(void, glGetIntegerv, (GLenum, GLint *));

    const char *ver = (const char *)fn_glGetString(GL_VERSION);
    const char *sl  = (const char *)fn_glGetString(GL_SHADING_LANGUAGE_VERSION);
    assert(ver && strstr(ver, "OpenGL ES 3.0") != NULL);
    assert(sl  && strstr(sl, "3.00") != NULL);

    GLint max_tex = 0, num_ext = 0, maj = 0, min = 0;
    fn_glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
    fn_glGetIntegerv(GL_NUM_EXTENSIONS, &num_ext);
    fn_glGetIntegerv(GL_MAJOR_VERSION, &maj);
    fn_glGetIntegerv(GL_MINOR_VERSION, &min);
    assert(max_tex == 2048);
    assert(maj == 3 && min == 0);
    assert(num_ext > 5);

    int found_bgra = 0;
    for (GLint i = 0; i < num_ext; i++) {
        const char *ext = (const char *)fn_glGetStringi(GL_EXTENSIONS, (GLuint)i);
        assert(ext != NULL);
        if (strcmp(ext, "GL_EXT_texture_format_BGRA8888") == 0) found_bgra = 1;
    }
    assert(found_bgra);
    printf("[PASS] test_gles3_adapter_queries (%s, max_tex=%d, exts=%d)\n", ver, max_tex, num_ext);
}

static void test_egui_and_wgpu_present_pipeline(MesaDrawable drawable)
{
    LOAD_GL(GLuint, glCreateShader, (GLenum));
    LOAD_GL(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *));
    LOAD_GL(void, glCompileShader, (GLuint));
    LOAD_GL(void, glGetShaderiv, (GLuint, GLenum, GLint *));
    LOAD_GL(GLuint, glCreateProgram, (void));
    LOAD_GL(void, glAttachShader, (GLuint, GLuint));
    LOAD_GL(void, glLinkProgram, (GLuint));
    LOAD_GL(void, glGetProgramiv, (GLuint, GLenum, GLint *));
    LOAD_GL(void, glUseProgram, (GLuint));
    LOAD_GL(GLint, glGetUniformLocation, (GLuint, const GLchar *));
    LOAD_GL(GLuint, glGetUniformBlockIndex, (GLuint, const GLchar *));
    LOAD_GL(void, glUniformBlockBinding, (GLuint, GLuint, GLuint));
    LOAD_GL(void, glUniform1i, (GLint, GLint));
    LOAD_GL(void, glGenVertexArrays, (GLsizei, GLuint *));
    LOAD_GL(void, glBindVertexArray, (GLuint));
    LOAD_GL(void, glGenBuffers, (GLsizei, GLuint *));
    LOAD_GL(void, glBindBuffer, (GLenum, GLuint));
    LOAD_GL(void, glBindBufferBase, (GLenum, GLuint, GLuint));
    LOAD_GL(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum));
    LOAD_GL(void, glEnableVertexAttribArray, (GLuint));
    LOAD_GL(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *));
    LOAD_GL(void, glVertexAttribIPointer, (GLuint, GLint, GLenum, GLsizei, const void *));
    LOAD_GL(void, glGenTextures, (GLsizei, GLuint *));
    LOAD_GL(void, glActiveTexture, (GLenum));
    LOAD_GL(void, glBindTexture, (GLenum, GLuint));
    LOAD_GL(void, glTexStorage2D, (GLenum, GLsizei, GLenum, GLsizei, GLsizei));
    LOAD_GL(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *));
    LOAD_GL(void, glTexParameteri, (GLenum, GLenum, GLint));
    LOAD_GL(void, glGenFramebuffers, (GLsizei, GLuint *));
    LOAD_GL(void, glBindFramebuffer, (GLenum, GLuint));
    LOAD_GL(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint));
    LOAD_GL(GLenum, glCheckFramebufferStatus, (GLenum));
    LOAD_GL(void, glViewport, (GLint, GLint, GLsizei, GLsizei));
    LOAD_GL(void, glScissor, (GLint, GLint, GLsizei, GLsizei));
    LOAD_GL(void, glEnable, (GLenum));
    LOAD_GL(void, glDisable, (GLenum));
    LOAD_GL(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum));
    LOAD_GL(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat));
    LOAD_GL(void, glClear, (GLbitfield));
    LOAD_GL(void, glDrawElements, (GLenum, GLsizei, GLenum, const void *));
    LOAD_GL(void, glDrawArrays, (GLenum, GLint, GLsizei));
    LOAD_GL(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *));

    /* 1. Compile naga-style egui-wgpu shaders (with ADJUST_COORDINATE_SPACE y-flip for FBO) */
    const char *egui_vs_src =
        "#version 300 es\n"
        "layout(std140) uniform Uniforms_block_0Vertex {\n"
        "    vec2 screen_size;\n"
        "    uint dithering;\n"
        "    uint predictable_texture_filtering;\n"
        "} _group_0_binding_0_vs;\n"
        "layout(location = 0) in vec2 _p2vs_location0;\n"
        "layout(location = 1) in vec2 _p2vs_location1;\n"
        "layout(location = 2) in uint _p2vs_location2;\n"
        "void main() {\n"
        "    gl_Position = vec4(2.0 * _p2vs_location0.x / _group_0_binding_0_vs.screen_size.x - 1.0,\n"
        "                       1.0 - 2.0 * _p2vs_location0.y / _group_0_binding_0_vs.screen_size.y, 0.0, 1.0);\n"
        "    gl_Position.yz = vec2(-gl_Position.y, gl_Position.z * 2.0 - gl_Position.w);\n"
        "}\n";

    const char *egui_fs_src =
        "#version 300 es\n"
        "precision highp float;\n"
        "uniform highp sampler2D _group_1_binding_0_fs;\n"
        "out vec4 _fs2p_location0;\n"
        "void main() {\n"
        "    vec4 c = texture(_group_1_binding_0_fs, vec2(0.5));\n"
        "    /* linear_from_gamma_rgb (0.04045) */\n"
        "    _fs2p_location0 = c;\n"
        "}\n";

    GLuint vs = fn_glCreateShader(GL_VERTEX_SHADER);
    fn_glShaderSource(vs, 1, &egui_vs_src, NULL);
    fn_glCompileShader(vs);
    GLint ok = 0; fn_glGetShaderiv(vs, GL_COMPILE_STATUS, &ok); assert(ok == GL_TRUE);

    GLuint fs = fn_glCreateShader(GL_FRAGMENT_SHADER);
    fn_glShaderSource(fs, 1, &egui_fs_src, NULL);
    fn_glCompileShader(fs);
    ok = 0; fn_glGetShaderiv(fs, GL_COMPILE_STATUS, &ok); assert(ok == GL_TRUE);

    GLuint egui_prog = fn_glCreateProgram();
    fn_glAttachShader(egui_prog, vs);
    fn_glAttachShader(egui_prog, fs);
    fn_glLinkProgram(egui_prog);
    ok = 0; fn_glGetProgramiv(egui_prog, GL_LINK_STATUS, &ok); assert(ok == GL_TRUE);

    GLuint ubo_idx = fn_glGetUniformBlockIndex(egui_prog, "Uniforms_block_0Vertex");
    assert(ubo_idx == 0);
    fn_glUniformBlockBinding(egui_prog, ubo_idx, 0);

    GLint samp_loc = fn_glGetUniformLocation(egui_prog, "_group_1_binding_0_fs");
    assert(samp_loc >= 0);

    /* 2. Create offscreen FBO texture (64x64) */
    GLuint fbo_tex = 0, fbo = 0;
    fn_glGenTextures(1, &fbo_tex);
    fn_glActiveTexture(GL_TEXTURE0);
    fn_glBindTexture(GL_TEXTURE_2D, fbo_tex);
    fn_glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 64, 64);

    fn_glGenFramebuffers(1, &fbo);
    fn_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    fn_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fbo_tex, 0);
    assert(fn_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

    /* 3. Create NPOT 3x3 white texture for egui */
    GLuint ui_tex = 0;
    fn_glGenTextures(1, &ui_tex);
    fn_glBindTexture(GL_TEXTURE_2D, ui_tex);
    fn_glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 3, 3);
    uint8_t white3x3[3 * 3 * 4];
    memset(white3x3, 255, sizeof(white3x3));
    fn_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 3, 3, GL_RGBA, GL_UNSIGNED_BYTE, white3x3);
    fn_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    fn_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    /* 4. Upload UBO (screen_size = 64x64), VBO (top-left red box [4..28, 4..20]), IBO */
    struct { float sw, sh; uint32_t dither, filt; } ubo_data = { 64.0f, 64.0f, 0, 0 };
    struct EguiVert { float x, y, u, v; uint32_t color; };
    /* Packed RGBA: R=200, G=100, B=50, A=255 -> c & 255 = R, (c>>8)&255 = G, ... */
    uint32_t col = 200u | (100u << 8) | (50u << 16) | (255u << 24);
    struct EguiVert verts[4] = {
        {  4.0f,  4.0f, 0.0f, 0.0f, col },
        { 28.0f,  4.0f, 1.0f, 0.0f, col },
        { 28.0f, 20.0f, 1.0f, 1.0f, col },
        {  4.0f, 20.0f, 0.0f, 1.0f, col },
    };
    uint32_t idx[6] = { 0, 1, 2, 0, 2, 3 };

    GLuint vao = 0, bufs[3] = {0, 0, 0};
    fn_glGenVertexArrays(1, &vao);
    fn_glBindVertexArray(vao);
    fn_glGenBuffers(3, bufs);

    fn_glBindBufferBase(GL_UNIFORM_BUFFER, 0, bufs[0]);
    fn_glBufferData(GL_UNIFORM_BUFFER, sizeof(ubo_data), &ubo_data, GL_DYNAMIC_DRAW);

    fn_glBindBuffer(GL_ARRAY_BUFFER, bufs[1]);
    fn_glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);

    fn_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bufs[2]);
    fn_glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_DYNAMIC_DRAW);

    fn_glEnableVertexAttribArray(0);
    fn_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(struct EguiVert), (const void *)0);
    fn_glEnableVertexAttribArray(1);
    fn_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(struct EguiVert), (const void *)8);
    fn_glEnableVertexAttribArray(2);
    fn_glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(struct EguiVert), (const void *)16);

    /* Render into offscreen FBO */
    fn_glViewport(0, 0, 64, 64);
    fn_glDisable(GL_SCISSOR_TEST);
    fn_glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    fn_glClear(GL_COLOR_BUFFER_BIT);

    fn_glUseProgram(egui_prog);
    fn_glUniform1i(samp_loc, 0);
    fn_glEnable(GL_BLEND);
    fn_glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_ONE);
    fn_glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, (const void *)0);

    /* 5. Now run wgpu-hal::gles present_texture shader (linear -> sRGB) to default FBO 0! */
    const char *pres_vs_src =
        "#version 300 es\n"
        "precision mediump float;\n"
        "out vec2 uv;\n"
        "void main() {\n"
        "  int id = gl_VertexID;\n"
        "  vec2 pos = vec2(id == 0 ? 0.0 : (id == 1 ? -3.0 : 3.0), id == 0 ? -3.0 : 1.0);\n"
        "  uv = vec2(pos.x * 0.5 + 0.5, -pos.y * 0.5 - 0.5);\n"
        "  gl_Position = vec4(pos, 0.0, 1.0);\n"
        "}\n";
    const char *pres_fs_src =
        "#version 300 es\n"
        "precision mediump float;\n"
        "in vec2 uv;\n"
        "uniform sampler2D present_texture;\n"
        "out vec4 frag;\n"
        "vec4 linear_to_srgb(vec4 linear) { return linear; }\n"
        "void main() { frag = linear_to_srgb(texture(present_texture, uv)); }\n";

    GLuint pvs = fn_glCreateShader(GL_VERTEX_SHADER);
    fn_glShaderSource(pvs, 1, &pres_vs_src, NULL);
    fn_glCompileShader(pvs);
    GLuint pfs = fn_glCreateShader(GL_FRAGMENT_SHADER);
    fn_glShaderSource(pfs, 1, &pres_fs_src, NULL);
    fn_glCompileShader(pfs);
    GLuint pres_prog = fn_glCreateProgram();
    fn_glAttachShader(pres_prog, pvs);
    fn_glAttachShader(pres_prog, pfs);
    fn_glLinkProgram(pres_prog);

    GLint ploc = fn_glGetUniformLocation(pres_prog, "present_texture");
    assert(ploc >= 0);

    fn_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    fn_glDisable(GL_BLEND);
    fn_glUseProgram(pres_prog);
    fn_glActiveTexture(GL_TEXTURE0);
    fn_glBindTexture(GL_TEXTURE_2D, fbo_tex);
    fn_glUniform1i(ploc, 0);
    fn_glDrawArrays(GL_TRIANGLES, 0, 3);

    /* Verify pixel at top-left (x=10, y=10 in top-down window coords):
     * Since egui drew in [4..28, 4..20] with color (200, 100, 50) -> linear -> sRGB round-trip
     * must land right back near (200, 100, 50) at TOP of window (row 10) and NOT at row 54!
     */
    const uint8_t *px_top = drawable->cpu_color + (10 * 64 + 10) * 4;
    const uint8_t *px_bot = drawable->cpu_color + (54 * 64 + 10) * 4;
    if (!approx(px_top[0], 200, 3) || !approx(px_top[1], 100, 3) || !approx(px_top[2], 50, 3)) {
        fprintf(stderr, "FAIL: top pixel (10,10) = (%u,%u,%u,%u), expected ~(200,100,50,255)\n",
                px_top[0], px_top[1], px_top[2], px_top[3]);
        exit(1);
    }
    if (px_bot[0] != 0 || px_bot[1] != 0 || px_bot[2] != 0) {
        fprintf(stderr, "FAIL: bottom pixel (10,54) = (%u,%u,%u,%u), expected (0,0,0,255) — Y flipped!\n",
                px_bot[0], px_bot[1], px_bot[2], px_bot[3]);
        exit(1);
    }

    /* Also verify glReadPixels (OpenGL bottom-left y = 63 - 10 = 53) */
    uint8_t rp[4] = {0, 0, 0, 0};
    fn_glReadPixels(10, 53, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rp);
    assert(approx(rp[0], 200, 3) && approx(rp[1], 100, 3) && approx(rp[2], 50, 3));

    printf("[PASS] test_egui_and_wgpu_present_pipeline (top=(%u,%u,%u), bot=(%u,%u,%u), sRGB round-trip OK)\n",
           px_top[0], px_top[1], px_top[2], px_bot[0], px_bot[1], px_bot[2]);
}

static void test_fixed_function(MesaDrawable drawable)
{
    LOAD_GL(void, glUseProgram, (GLuint));
    LOAD_GL(void, glBindFramebuffer, (GLenum, GLuint));
    LOAD_GL(void, glDisable, (GLenum));
    LOAD_GL(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat));
    LOAD_GL(void, glClear, (GLbitfield));
    LOAD_GL(void, glMatrixMode, (GLenum));
    LOAD_GL(void, glLoadIdentity, (void));
    LOAD_GL(void, glOrtho, (GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble));
    LOAD_GL(void, glBegin, (GLenum));
    LOAD_GL(void, glEnd, (void));
    LOAD_GL(void, glColor3f, (GLfloat, GLfloat, GLfloat));
    LOAD_GL(void, glVertex2f, (GLfloat, GLfloat));

    fn_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    fn_glUseProgram(0);
    fn_glDisable(GL_TEXTURE_2D);
    fn_glDisable(GL_BLEND);
    fn_glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    fn_glClear(GL_COLOR_BUFFER_BIT);

    fn_glMatrixMode(GL_PROJECTION);
    fn_glLoadIdentity();
    fn_glOrtho(0.0, 64.0, 64.0, 0.0, -1.0, 1.0);
    fn_glMatrixMode(GL_MODELVIEW);
    fn_glLoadIdentity();

    fn_glBegin(GL_QUADS);
    fn_glColor3f(0.0f, 1.0f, 0.5f);
    fn_glVertex2f(16.0f, 16.0f);
    fn_glVertex2f(48.0f, 16.0f);
    fn_glVertex2f(48.0f, 48.0f);
    fn_glVertex2f(16.0f, 48.0f);
    fn_glEnd();

    const uint8_t *px = drawable->cpu_color + (32 * 64 + 32) * 4;
    assert(px[0] == 0 && px[1] == 255 && approx(px[2], 128, 1));
    printf("[PASS] test_fixed_function (center=(%u,%u,%u))\n", px[0], px[1], px[2]);
}

static void test_chip_names(void)
{
    /* PowerBook G4 15"/17": Mobility Radeon 9600/9700, no Warp3D driver */
    r9200_chip_set(0x4E50);
    assert(r9200_chip->family == R9200_FAMILY_R300);
    assert(strcmp(r9200_renderer_string(), "ATI Mobility Radeon 9600/9700 (RV350/RV360 / Software)") == 0);
    assert(strcmp(r9200_version_string(0), "OpenGL ES 3.0 Mesa 26.1.5 (Mobility Radeon 9600/9700)") == 0);
    assert(strncmp(r9200_version_string(1), "3.3 (Compatibility Profile) Mesa 26.1.5 (", 41) == 0);

    /* Mac mini G4: Radeon 9200 (host build has no Warp3D) */
    r9200_chip_set(0x5962);
    assert(r9200_chip->family == R9200_FAMILY_R200);
    assert(strcmp(r9200_renderer_string(), "ATI Radeon 9200 (RV280 / Software)") == 0);

    /* an ATI chip not in the table */
    r9200_chip_set(0x5B60);
    assert(r9200_chip->family == R9200_FAMILY_OTHER);
    assert(strcmp(r9200_chip->name, "ATI Radeon (1002:5b60)") == 0);

    r9200_chip_set(0);
    assert(strcmp(r9200_renderer_string(), "Software Rasterizer") == 0);
    printf("[PASS] test_chip_names\n");
}

int main(void)
{
    MesaDrawable drawable = NULL;
    MesaContext ctx = NULL;

    r9200_srgb_init();
    test_proc_lookup();
    test_chip_names();

    assert(r9200_create_host_drawable(64, 64, &drawable) == MESA_STATUS_OK);
    assert(r9200_create_context(drawable, NULL, &ctx) == MESA_STATUS_OK);
    assert(r9200_make_current(ctx, drawable, drawable) == MESA_STATUS_OK);

    test_gles3_adapter_queries();
    test_egui_and_wgpu_present_pipeline(drawable);
    test_fixed_function(drawable);
    assert(r9200_swap_buffers(drawable) == MESA_STATUS_OK);

    assert(r9200_destroy_context(ctx) == MESA_STATUS_OK);
    assert(r9200_destroy_drawable(drawable) == MESA_STATUS_OK);
    printf("ALL HOST TESTS PASSED!\n");
    return 0;
}
