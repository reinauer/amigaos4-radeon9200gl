/* SPDX-License-Identifier: MIT */
/*
 * Native AmigaOS 4 test program for amigaos4-radeon9200gl (mesa.library 1.2).
 * Opens mesa.library 1.2, creates a Workbench window + GLES 3.0 context using
 * the exact same TagItem lifecycle as PdfCraft/egui-wgpu, prints GL strings,
 * and renders a textured + vertex-colored quad until the window is closed.
 * With DEPTH it also draws two intersecting quads with the depth test on
 * (red tilted in z, blue flat): red in front left of the crossing, blue right.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include <exec/exec.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/mesa.h>
#include <interfaces/mesa.h>
#include <mesa/mesa_defs.h>
#include <GLES3/gl3.h>

struct Library        *IntuitionBase = NULL;
struct IntuitionIFace *IIntuition    = NULL;
struct Library        *MesaBase      = NULL;
struct MesaIFace      *IMesa         = NULL;

int main(int argc, char **argv)
{
    /* r9200_gltest [DEPTH] [RESIZE w h [w h ...]]: RESIZE sets the window's
       inner size to each pair in turn, one frame apart, and stays at the last */
    int depth_scene = 0;
    int resize[16], nresize = 0, next_resize = 0;
    for (int a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "DEPTH")) depth_scene = 1;
        else if (!strcmp(argv[a], "RESIZE")) {
            while (a + 2 < argc && nresize + 2 <= 16 && atoi(argv[a + 1]) > 0) {
                resize[nresize++] = atoi(argv[a + 1]);
                resize[nresize++] = atoi(argv[a + 2]);
                a += 2;
            }
        }
    }
    struct Window *win = NULL;
    MesaDrawable drawable = NULL;
    MesaContext ctx = NULL;
    MesaStatus st;

    IntuitionBase = IExec->OpenLibrary("intuition.library", 50);
    if (IntuitionBase)
        IIntuition = (struct IntuitionIFace *)IExec->GetInterface(IntuitionBase, "main", 1, NULL);
    if (!IIntuition) {
        printf("ERROR: Could not open intuition.library v50+\n");
        return 10;
    }

    MesaBase = IExec->OpenLibrary(MESA_LIBRARY_NAME, 1);
    if (!MesaBase) {
        printf("ERROR: Could not open mesa.library v1+\n");
        return 10;
    }
    printf("Opened %s %u.%u\n", MesaBase->lib_Node.ln_Name,
           (unsigned)MesaBase->lib_Version, (unsigned)MesaBase->lib_Revision);

    IMesa = (struct MesaIFace *)IExec->GetInterface(MesaBase, MESA_MAIN_INTERFACE_NAME,
                                                    MESA_MAIN_INTERFACE_VERSION, NULL);
    if (!IMesa) {
        printf("ERROR: Could not get Mesa main interface v1\n");
        IExec->CloseLibrary(MesaBase);
        return 10;
    }

    win = IIntuition->OpenWindowTags(
        NULL,
        WA_Title,        (Tag)"mesa.library Radeon 9200 Test (GLES 3.0)",
        WA_Left,         100,
        WA_Top,          80,
        WA_InnerWidth,   480,
        WA_InnerHeight,  320,
        WA_MinWidth,     64,
        WA_MinHeight,    48,
        WA_MaxWidth,     ~0U,
        WA_MaxHeight,    ~0U,
        WA_Flags,        WFLG_CLOSEGADGET | WFLG_DRAGBAR | WFLG_DEPTHGADGET |
                         WFLG_SIZEGADGET | WFLG_ACTIVATE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE,
        TAG_DONE);
    if (!win) {
        printf("ERROR: Could not open window\n");
        goto cleanup;
    }

    {
        struct TagItem dtags[] = {
            { MESA_DRAWABLE_DOUBLE_BUFFERED, TRUE },
            { TAG_DONE, 0 }
        };
        st = IMesa->MesaCreateWindowDrawable(win, dtags, &drawable);
        if (st != MESA_STATUS_OK) {
            printf("ERROR: MesaCreateWindowDrawable failed (%d)\n", (int)st);
            goto cleanup;
        }
    }

    {
        struct TagItem ctags[] = {
            { MESA_CONTEXT_API,           MESA_API_GLES2 },
            { MESA_CONTEXT_PROFILE,       MESA_PROFILE_ES },
            { MESA_CONTEXT_MAJOR_VERSION, 3 },
            { MESA_CONTEXT_MINOR_VERSION, 0 },
            { TAG_DONE, 0 }
        };
        st = IMesa->MesaCreateContext(drawable, ctags, &ctx);
        if (st != MESA_STATUS_OK) {
            printf("ERROR: MesaCreateContext(GLES 3.0) failed (%d)\n", (int)st);
            goto cleanup;
        }
    }

    st = IMesa->MesaMakeCurrent(ctx, drawable, drawable);
    if (st != MESA_STATUS_OK) {
        printf("ERROR: MesaMakeCurrent failed (%d)\n", (int)st);
        goto cleanup;
    }

    printf("GL_VENDOR:   %s\n", (const char *)IMesa->glGetString(GL_VENDOR));
    printf("GL_RENDERER: %s\n", (const char *)IMesa->glGetString(GL_RENDERER));
    printf("GL_VERSION:  %s\n", (const char *)IMesa->glGetString(GL_VERSION));
    printf("GLSL:        %s\n", (const char *)IMesa->glGetString(GL_SHADING_LANGUAGE_VERSION));

    /* Draw a simple egui-style colored textured panel */
    const char *vs_src =
        "#version 300 es\n"
        "layout(std140) uniform Uniforms_block_0Vertex { vec2 screen_size; uint d; uint f; } u;\n"
        "layout(location = 0) in vec2 a_pos;\n"
        "layout(location = 1) in vec2 a_uv;\n"
        "layout(location = 2) in uint a_col;\n"
        "void main() { gl_Position = vec4(2.0 * a_pos.x / u.screen_size.x - 1.0, 1.0 - 2.0 * a_pos.y / u.screen_size.y, 0.0, 1.0); }\n";
    const char *fs_src =
        "#version 300 es\n"
        "precision highp float;\n"
        "uniform highp sampler2D u_tex;\n"
        "out vec4 o;\n"
        "void main() { o = texture(u_tex, vec2(0.5)); }\n";

    GLuint vs = IMesa->glCreateShader(GL_VERTEX_SHADER);
    IMesa->glShaderSource(vs, 1, &vs_src, NULL);
    IMesa->glCompileShader(vs);
    GLuint fs = IMesa->glCreateShader(GL_FRAGMENT_SHADER);
    IMesa->glShaderSource(fs, 1, &fs_src, NULL);
    IMesa->glCompileShader(fs);
    GLuint prog = IMesa->glCreateProgram();
    IMesa->glAttachShader(prog, vs);
    IMesa->glAttachShader(prog, fs);
    IMesa->glLinkProgram(prog);

    GLuint ubo_idx = IMesa->glGetUniformBlockIndex(prog, "Uniforms_block_0Vertex");
    IMesa->glUniformBlockBinding(prog, ubo_idx, 0);

    GLuint tex = 0;
    IMesa->glGenTextures(1, &tex);
    IMesa->glBindTexture(GL_TEXTURE_2D, tex);
    uint8_t checker[4 * 4 * 4];
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            uint8_t c = ((x ^ y) & 1) ? 255 : 180;
            uint8_t *p = &checker[(y * 4 + x) * 4];
            p[0] = c; p[1] = c; p[2] = c; p[3] = 255;
        }
    }
    IMesa->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, checker);
    IMesa->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    IMesa->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    struct { float x, y, u, v; uint32_t col; } verts[4] = {
        {  40.0f,  40.0f, 0.0f, 0.0f, 0xFF3060FFu },
        { 440.0f,  40.0f, 1.0f, 0.0f, 0xFF30FF60u },
        { 440.0f, 280.0f, 1.0f, 1.0f, 0xFFFF6030u },
        {  40.0f, 280.0f, 0.0f, 1.0f, 0xFFFFFF30u }
    };
    uint32_t idx[6] = { 0, 1, 2, 0, 2, 3 };
    struct { float sw, sh; uint32_t d, f; } ubo_data = { 480.0f, 320.0f, 0, 0 };

    GLuint vao = 0, bufs[3] = {0, 0, 0};
    IMesa->glGenVertexArrays(1, &vao);
    IMesa->glBindVertexArray(vao);
    IMesa->glGenBuffers(3, bufs);
    IMesa->glBindBufferBase(GL_UNIFORM_BUFFER, 0, bufs[0]);
    IMesa->glBufferData(GL_UNIFORM_BUFFER, sizeof(ubo_data), &ubo_data, GL_STATIC_DRAW);
    IMesa->glBindBuffer(GL_ARRAY_BUFFER, bufs[1]);
    IMesa->glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    IMesa->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bufs[2]);
    IMesa->glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
    IMesa->glEnableVertexAttribArray(0);
    IMesa->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 20, (const void *)0);
    IMesa->glEnableVertexAttribArray(1);
    IMesa->glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (const void *)8);
    IMesa->glEnableVertexAttribArray(2);
    IMesa->glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, 20, (const void *)16);

    /* DEPTH: two quads in clip space, position xyz + colour rgba */
    GLuint zprog = 0, zvao = 0, zbufs[2] = { 0, 0 };
    if (depth_scene) {
        const char *zvs =
            "#version 300 es\n"
            "layout(location = 0) in vec3 a_pos;\n"
            "layout(location = 1) in vec4 a_col;\n"
            "out vec4 v_col;\n"
            "void main() { gl_Position = vec4(a_pos, 1.0); v_col = a_col; }\n";
        const char *zfs =
            "#version 300 es\n"
            "precision mediump float;\n"
            "in vec4 v_col;\n"
            "out vec4 o;\n"
            "void main() { o = v_col; }\n";
        GLuint a = IMesa->glCreateShader(GL_VERTEX_SHADER);
        IMesa->glShaderSource(a, 1, &zvs, NULL);
        IMesa->glCompileShader(a);
        GLuint b = IMesa->glCreateShader(GL_FRAGMENT_SHADER);
        IMesa->glShaderSource(b, 1, &zfs, NULL);
        IMesa->glCompileShader(b);
        zprog = IMesa->glCreateProgram();
        IMesa->glAttachShader(zprog, a);
        IMesa->glAttachShader(zprog, b);
        IMesa->glLinkProgram(zprog);
        static const float zv[8][7] = {
            /* red: z -0.5 on the left to 0.5 on the right */
            { -0.8f, -0.6f, -0.5f, 1, 0, 0, 1 }, { 0.4f, -0.6f, 0.5f, 1, 0, 0, 1 },
            {  0.4f,  0.4f,  0.5f, 1, 0, 0, 1 }, { -0.8f, 0.4f, -0.5f, 1, 0, 0, 1 },
            /* blue: z 0 */
            { -0.4f, -0.4f, 0.0f, 0, 0, 1, 1 }, { 0.8f, -0.4f, 0.0f, 0, 0, 1, 1 },
            {  0.8f,  0.6f, 0.0f, 0, 0, 1, 1 }, { -0.4f, 0.6f, 0.0f, 0, 0, 1, 1 },
        };
        static const uint32_t zi[12] = { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };
        IMesa->glGenVertexArrays(1, &zvao);
        IMesa->glBindVertexArray(zvao);
        IMesa->glGenBuffers(2, zbufs);
        IMesa->glBindBuffer(GL_ARRAY_BUFFER, zbufs[0]);
        IMesa->glBufferData(GL_ARRAY_BUFFER, sizeof(zv), zv, GL_STATIC_DRAW);
        IMesa->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, zbufs[1]);
        IMesa->glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(zi), zi, GL_STATIC_DRAW);
        IMesa->glEnableVertexAttribArray(0);
        IMesa->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 28, (const void *)0);
        IMesa->glEnableVertexAttribArray(1);
        IMesa->glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 28, (const void *)12);
        IMesa->glBindVertexArray(vao);
    }

    int running = 1, redraw = 0, settled = 1;
    while (running) {
        int iw = win->Width - win->BorderLeft - win->BorderRight;
        int ih = win->Height - win->BorderTop - win->BorderBottom;
        if (iw < 1) iw = 1;
        if (ih < 1) ih = 1;
        ubo_data.sw = (float)iw;
        ubo_data.sh = (float)ih;
        IMesa->glBindBuffer(GL_UNIFORM_BUFFER, bufs[0]);
        IMesa->glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(ubo_data), &ubo_data);

        IMesa->glViewport(0, 0, iw, ih);
        IMesa->glClearColor(0.12f, 0.14f, 0.18f, 1.0f);
        IMesa->glClearDepthf(1.0f);
        IMesa->glClear(GL_COLOR_BUFFER_BIT | (depth_scene ? GL_DEPTH_BUFFER_BIT : 0));
        IMesa->glUseProgram(prog);
        IMesa->glBindVertexArray(vao);
        IMesa->glUniform1i(IMesa->glGetUniformLocation(prog, "u_tex"), 0);
        IMesa->glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, (const void *)0);
        if (depth_scene) {
            IMesa->glEnable(GL_DEPTH_TEST);
            IMesa->glDepthFunc(GL_LESS);
            IMesa->glUseProgram(zprog);
            IMesa->glBindVertexArray(zvao);
            IMesa->glDrawElements(GL_TRIANGLES, 12, GL_UNSIGNED_INT, (const void *)0);
            IMesa->glDisable(GL_DEPTH_TEST);
        }
        IMesa->MesaSwapBuffers(drawable);

        if (settled && next_resize < nresize) {
            IDOS->Delay(25);
            IIntuition->ChangeWindowBox(win, win->LeftEdge, win->TopEdge,
                resize[next_resize] + win->BorderLeft + win->BorderRight,
                resize[next_resize + 1] + win->BorderTop + win->BorderBottom);
            next_resize += 2;
            settled = 0;   /* next request only once this one is drawn */
        }

        /* the drawable takes the new window size in MesaSwapBuffers, so
           after a resize draw one more frame at the new size */
        if (!redraw) IExec->WaitPort(win->UserPort);
        else settled = 1;
        redraw = 0;
        struct IntuiMessage *msg;
        while ((msg = (struct IntuiMessage *)IExec->GetMsg(win->UserPort)) != NULL) {
            if (msg->Class == IDCMP_CLOSEWINDOW) running = 0;
            if (msg->Class == IDCMP_NEWSIZE) redraw = 1;
            IExec->ReplyMsg((struct Message *)msg);
        }
    }

cleanup:
    if (ctx)           IMesa->MesaDestroyContext(ctx);
    if (drawable)      IMesa->MesaDestroyDrawable(drawable);
    if (win)           IIntuition->CloseWindow(win);
    if (IMesa)         IExec->DropInterface((struct Interface *)IMesa);
    if (MesaBase)      IExec->CloseLibrary(MesaBase);
    if (IIntuition)    IExec->DropInterface((struct Interface *)IIntuition);
    if (IntuitionBase) IExec->CloseLibrary(IntuitionBase);
    return 0;
}
