/* SPDX-License-Identifier: MIT */
/*
 * r300probe: look at how AmigaOS drives the Radeon's command processor,
 * as groundwork for a native R300 (Radeon 9500-9800) 3D backend.
 *
 *   r300probe            read-only: radeoncp.resource, CP ring registers,
 *                        and the ring words around the read pointer
 *   r300probe WRITETEST  submits one type-0 packet through radeoncp that
 *                        writes RB3D_COLOROFFSET3 (render target 3, unused
 *                        by the 2D driver) and reads the register back
 *   r300probe CLEARTEST [OPEN] [FMT565] [STATE] [VAPCNTL] [CODE0] [LIST]
 *                       [DIRECT] [COL=n] [MSPOS] [RESET] [PIXELS] [CONST] [EDGE=n] [GOURAUD] [BLEND] [VS] [VSDBG=n] [TEX] [TEXLOC=n] [VIEWPORT] [WSCALE=w] [CLIPZ] [ZRAMP] [B32] [CSWAP=n] [BILINEAR] [MATRIX=n] [NOPERSP] [ZTEST] [ZFUNC=n] [ZSCALE=f] [ADDR]
 *                        draws one flat-coloured quad with the 3D engine into
 *                        the middle of a 64x64 VRAM bitmap and checks the
 *                        pixels inside and outside it. OPEN: scissor and clip
 *                        rectangles open to 8191; FMT565: shader output
 *                        C_6_5_6; STATE: radeoncp alloc/set_3d_state first;
 *                        VAPCNTL: set VAP_CNTL (10 PVS slots), GA_ENHANCE;
 *                        CODE0: US_CODE_OFFSET.ALU_SIZE 0; LIST: triangle
 *                        list; DIRECT: vertices by type-0 writes to
 *                        VAP_PORT_DATA0; COL=n: colour input vector n (default 2);
 *                        MSPOS: multisample positions at the pixel centre;
 *                        RESET: 3D pipe reset (R5xx guide 10.4.1) first;
 *                        PIXELS: print the quad's pixels afterwards;
 *                        CONST: the shader outputs grey 0.5 instead of the colour;
 *                        EDGE=n: SC_EDGERULE value;
 *                        GOURAUD: red, green, blue, white at the corners;
 *                        BLEND: alpha 0.5 over a dark grey background
 *                        (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA). Every
 *                        pixel is checked against the expected colour;
 *                        VS: a pass-through vertex shader instead of the
 *                        bypass (colour to input vector 1); VSDBG=n: shader
 *                        experiments, see the code; TEX: modulate by an
 *                        8x8 RGB565 texture (point sampled), vertex colour
 *                        white unless GOURAUD; TEXLOC=n: its input vector
 *                        (default 2 with VS, 6 in the bypass); TEXDBG=1: no
 *                        texture lookup, the coordinate is output as colour;
 *                        VIEWPORT: vertices in GL clip coordinates, mapped by
 *                        the viewport transform; WSCALE=w: all of x,y,z,w
 *                        times w; CLIPZ: clipping on, z from -0.5 to 3 across
 *                        the quad, so the right 4/7 must be clipped away;
 *                        ZRAMP: the same quad with clipping off (control);
 *                        B32: ARGB8888 target (in a 16-bit bitmap twice as
 *                        wide); CSWAP=n: RB3D_COLORPITCH0 endian swap (no
 *                        effect seen);
 *                        BILINEAR: texture with bilinear filtering;
 *                        MATRIX=n: object-space quad transformed by a 4x4
 *                        matrix in PVS constants (implies VS, VIEWPORT): 1
 *                        scale, 2 rotate 90, 3 tilted perspective;
 *                        NOPERSP: GB_SELECT.W_SELECT = 1.0 (no perspective
 *                        correction) even with VIEWPORT / MATRIX;
 *                        ZTEST: a 16-bit Z buffer in spare rows of the
 *                        bitmap (cleared to 0xffff by the CPU), the quad
 *                        with window z 0.25 (left) to 0.75 (right), then a
 *                        flat blue quad at z 0.5 over it: with ZFUNC=n (1
 *                        less, the default) the right half turns blue. The
 *                        Z values are read back and checked (implies
 *                        VIEWPORT); ZSCALE=f: SU_DEPTH_SCALE (default 2^24 - 1:
 *                        depth is converted to 24-bit fixed point and the
 *                        16-bit format keeps the top 16 bits);
 *                        ADDR: no drawing, a ZB_ZPASS_ADDR write into the
 *                        bitmap to check the GPU address of VRAM.
 *                        So far (2026-12-23) it runs without a hang but draws
 *                        nothing in any variant.
 *
 * Do not read 3D registers in bulk: a read of every readable register in the
 * R3xx guide hung the PowerBook5,7 (which one is not known).
 *   r300probe SIZETEST   the same packet after two fillers, submitted with
 *                        size 8: it runs only if submit() counts dwords
 *
 * Register offsets and fields are from AMD's public "R5xx Acceleration"
 * v1.5 guide (CP registers) and "Radeon R3xx 3D Register Reference".
 * ATIRadeon.chip runs the register aperture big-endian, so plain loads
 * through radeoncp's register pointer give the register values.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <graphics/gfx.h>
#include <proto/intuition.h>
#include <intuition/screens.h>
#include <resources/radeoncp.h>

#define CP_RB_BASE      0x0700
#define CP_RB_CNTL      0x0704
#define CP_RB_RPTR_ADDR 0x070c
#define CP_RB_RPTR      0x0710
#define CP_RB_WPTR      0x0714
#define CP_IB_BASE      0x0738
#define CP_IB_BUFSZ     0x073c
#define CP_CSQ_CNTL     0x0740
#define CP_ME_CNTL      0x07d0
#define CP_STAT         0x07c0
#define RB3D_COLOROFFSET3 0x4e34

/* PM4 packets (R5xx Acceleration guide, 6.1) */
#define PKT0(reg, n)  ((uint32)(((n) - 1) << 16) | ((reg) >> 2))
#define PKT2          0x80000000u

/* One type-0 write, padded with type-2 fillers. submit() is given 8: if it
   counts bytes the GPU gets the packet alone, if it counts dwords it gets
   the packet and six fillers. Either way only whole packets are sent. */
static int write_test(struct RadeonCPRes *res, radeon_dev d, int skip)
{
    static uint32 buf[32];
    uint32 before = RADEON_DEV_READ(d, RB3D_COLOROFFSET3);
    uint32 value = (before == 0x00a5a000) ? 0x005a5000 : 0x00a5a000;

    for (int i = 0; i < 32; i++) buf[i] = PKT2;
    buf[skip + 0] = PKT0(RB3D_COLOROFFSET3, 1);
    buf[skip + 1] = value;
    printf("RB3D_COLOROFFSET3 before %08lx, packet at dword %d: %08lx %08lx\n",
           (unsigned long)before, skip, (unsigned long)buf[skip], (unsigned long)buf[skip + 1]);

    /* lock's return value is not documented: print it, always unlock */
    int lk = res->lock(d);
    res->submit(d, buf, 8);
    if (res->Version >= 2 && res->flush)
        res->flush(d);
    int idle = res->wait_idle(d);
    uint32 after = RADEON_DEV_READ(d, RB3D_COLOROFFSET3);
    res->unlock(d);

    printf("lock %d, ", lk);
    printf("wait_idle %d, RB3D_COLOROFFSET3 after %08lx: %s\n", idle, (unsigned long)after,
           after == value ? "packet executed" : "no change");
    printf("CP_STAT %08lx\n", (unsigned long)RADEON_DEV_READ(d, CP_STAT));
    return after == value ? 0 : 5;
}

static const char *swap_name(unsigned v)
{
    static const char *n[] = { "none", "16-bit", "32-bit", "half-dword" };
    return n[v & 3];
}

static const char *csq_mode(unsigned m)
{
    switch (m) {
        case 0: return "primary off, indirect off";
        case 1: return "primary PIO, indirect off";
        case 2: return "primary bus-master, indirect off";
        case 3: case 5: case 7: return "primary PIO, indirect bus-master";
        case 4: case 6: case 8: return "primary bus-master, indirect bus-master";
        case 15: return "primary PIO, indirect PIO";
        default: return "reserved";
    }
}


/* ---- CLEARTEST ------------------------------------------------------------
   Register fields from the R3xx 3D register guide; 3D_DRAW_IMMD_2 (type-3
   opcode 0x35) from the R5xx guide, 6.2.3.5. Vertex shader bypassed
   (VAP_CNTL_STATUS.PVS_BYPASS): positions are window pixels, colour goes
   through the rasterizer to a one-instruction pixel shader (out = colour). */
#define PKT3(op, n)   ((uint32)(0xC0000000u | (((n) - 1) << 16) | ((op) << 8)))

static uint32 cbuf[512];
static int cn;
static void R(uint32 reg, uint32 val) { cbuf[cn++] = PKT0(reg, 1); cbuf[cn++] = val; }
static uint32 fbits(float f) { union { float f; uint32 u; } x; x.f = f; return x.u; }

struct copts { int open, fmt565, use_state, vapcntl, code0, list, direct, colloc, addrtest, mspos, reset, dump, konst, edge, scopen, clipopen, noofs; long sc0, sc1; int gouraud, blend, vs, vsdbg, tex, texloc, texdbg, vp, clipz, zramp, b32, cswap, bilinear, matrix, nopersp, ztest, zfunc; float wscale, zscale; };

/* the TEX texture: 8x8 RGB565 in spare rows (TROW..) of the target bitmap.
   (A second bitmap, allocated and locked while the first was locked, was in
   both runs that froze the 5,7; one bitmap and one lock avoid the question.) */
enum { TW = 8, TH = 8, TROW = 72 };
static uint16 texel(int tx, int ty)
{
    return (uint16)(((tx * 4 + 3) << 11) | ((ty * 8 + 7) << 5) | (((tx + ty) & 1) ? 31 : 0));
}

static void texel_rgb(int tx, int ty, float c[3])
{
    uint16 t = texel(tx, ty);
    c[0] = ((t >> 11) & 31) / 31.0f; c[1] = ((t >> 5) & 63) / 63.0f; c[2] = (t & 31) / 31.0f;
}

/* the texture at (s, t): point sampled, or bilinear with the texel centres at
   (i + 0.5) / 8 and the edges clamped to the last texel */
static void sample_tex(float s, float t, int bilinear, float out[3])
{
    if (!bilinear) {
        int tx = (int)(s * TW), ty = (int)(t * TH);
        if (tx > TW - 1) tx = TW - 1;
        if (ty > TH - 1) ty = TH - 1;
        texel_rgb(tx, ty, out);
        return;
    }
    float u = s * TW - 0.5f, v = t * TH - 0.5f;
    int i0 = (int)(u + 16) - 16, j0 = (int)(v + 16) - 16;   /* floor */
    float fu = u - i0, fv = v - j0;
    int i1 = i0 + 1, j1 = j0 + 1;
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 > TW - 1) i1 = TW - 1;
    if (j1 > TH - 1) j1 = TH - 1;
    float a[3], b[3], c[3], d[3];
    texel_rgb(i0, j0, a); texel_rgb(i1, j0, b); texel_rgb(i0, j1, c); texel_rgb(i1, j1, d);
    for (int k = 0; k < 3; k++)
        out[k] = (a[k] * (1 - fu) + b[k] * fu) * (1 - fv) + (c[k] * (1 - fu) + d[k] * fu) * fv;
}

/* The register aperture swaps bytes within 16-bit units (for the 16-bit
   Workbench), so the CPU reads a little-endian ARGB8888 dword with its two
   halves exchanged: ARGB ffff7f40 reads as 7f40ffff. (RB3D_COLORPITCH0's
   COLORENDIAN changed nothing.) halfswap() converts both ways. */
/* ZB_ZSTENCILCNTL.ZFUNC: does a fragment at z pass against the stored zb? */
static int zcmp(int f, float z, float zb)
{
    switch (f & 7) {
    case 1: return z < zb;  case 2: return z <= zb; case 3: return z == zb;
    case 4: return z >= zb; case 5: return z > zb;  case 6: return z != zb;
    case 7: return 1;       default: return 0;
    }
}
static uint32 halfswap(uint32 v) { return (v << 16) | (v >> 16); }

/* a target pixel as the CPU reads it: RGB565, or ARGB8888 (halves swapped) */
static void decode_px(uint32 v, int b32, int got[3])
{
    if (b32) { v = halfswap(v); got[0] = (v >> 16) & 255; got[1] = (v >> 8) & 255; got[2] = v & 255; }
    else     { got[0] = (v >> 11) & 31;  got[1] = (v >> 5) & 63;  got[2] = v & 31; }
}

/* MATRIX=n: the object-space quad (+-1, +-1, 0) to GL clip coordinates.
   1: scale 0.5 (the usual 32x32 square); 2: rotated 90 degrees about z, then
   scaled; 3: tilted 60 degrees back about x, moved to z = -3 and projected
   with a GL perspective matrix (cot(fov/2) = 2, near 1, far 10). */
static void build_matrix(int m, float M[4][4])
{
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) M[r][c] = r == c ? 1.0f : 0.0f;
    if (m == 1) { M[0][0] = M[1][1] = 0.5f; }
    else if (m == 2) { M[0][0] = 0; M[0][1] = -0.5f; M[1][0] = 0.5f; M[1][1] = 0; }
    else if (m == 3) {
        const float f = 2.0f, n = 1.0f, fr = 10.0f, c = 0.5f, sn = 0.8660254f;  /* cos, sin 60 */
        /* view = T(0,0,-3) * Rx(-60): y' = c*y + sn*z, z' = -sn*y + c*z - 3 */
        float V[4][4] = { { 1, 0, 0, 0 }, { 0, c, sn, 0 }, { 0, -sn, c, -3 }, { 0, 0, 0, 1 } };
        float P[4][4] = { { f, 0, 0, 0 }, { 0, f, 0, 0 },
                          { 0, 0, (fr + n) / (n - fr), 2 * fr * n / (n - fr) }, { 0, 0, -1, 0 } };
        for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) {
            float a = 0;
            for (int j = 0; j < 4; j++) a += P[r][j] * V[j][k];
            M[r][k] = a;
        }
    }
}

static int clear_test(struct RadeonCPRes *res, radeon_dev d, const struct copts *o)
{
    int open = o->open, fmt565 = o->fmt565, use_state = o->use_state;
    enum { W = 64, H = 64, X0 = 16, Y0 = 16, X1 = 48, Y1 = 48 };
    /* a friend of the Workbench screen's bitmap lands in VRAM (16-bit here) */
    struct Screen *wb = IIntuition->LockPubScreen(NULL);
    if (!wb) { printf("no Workbench screen\n"); return 10; }
    uint32 depth = IGraphics->GetBitMapAttr(wb->RastPort.BitMap, BMA_DEPTH);
    /* B32: a 16-bit bitmap twice as wide, used as a 64-pixel ARGB8888 target
       (a 32-bit bitmap was placed in main RAM, not VRAM) */
    /* ZTEST: the Z buffer after the texture rows, 2K aligned: up to 16 rows
       of alignment (bytes per row >= 128) and 64 rows of Z */
    enum { ZROW0 = TROW + TH, ZROWS = ZROW0 + 16 + H + 1 };
    struct BitMap *bm = IGraphics->AllocBitMap(o->b32 ? 2 * W : W, o->ztest ? ZROWS : o->tex ? TROW + TH : H, depth, BMF_DISPLAYABLE | BMF_MINPLANES,
                                               wb->RastPort.BitMap);
    IIntuition->UnlockPubScreen(NULL, wb);
    if (!bm) { printf("AllocBitMap failed\n"); return 10; }
    if (depth != 16) { printf("screen depth %lu: this test handles 16-bit only\n", (unsigned long)depth);
                       IGraphics->FreeBitMap(bm); return 10; }
    /* background: a marker, or with BLEND a dark grey to blend over */
    const int b32 = o->b32;
    /* as the CPU writes and reads it; ARGB ff3c3c3c for the 32-bit blend */
    const uint32 marker = b32 ? (o->blend ? halfswap(0xff3c3c3cu) : 0x5a5a5a5au) : (o->blend ? 0x39e7u : 0x5a5au);

    APTR base = NULL; uint32 bpr = 0;
    APTR lock = IGraphics->LockBitMapTags(bm, LBM_BaseAddress, &base, LBM_BytesPerRow, &bpr, TAG_DONE);
    if (!lock) { printf("LockBitMap failed\n"); IGraphics->FreeBitMap(bm); return 10; }

    uint8 *fb = (uint8 *)d->framebuffer;
    uint32 off = (uint32)base - (uint32)fb;
    uint32 gpu = (uint32)d->framebuffer_physical + off;
    printf("bitmap %p, %lu bytes per row, aperture offset %08lx, GPU address %08lx\n",
           base, (unsigned long)bpr, (unsigned long)off, (unsigned long)gpu);
    if ((uint32)base < (uint32)fb || off >= 0x10000000 || (gpu & 31) || ((bpr / 2) & 1)) {
        printf("bitmap not in VRAM, or not 32-byte aligned / even pitch: not drawing\n");
        IGraphics->UnlockBitMap(lock); IGraphics->FreeBitMap(bm); return 10;
    }

    uint32 texgpu = 0, texpitch = 0;
    if (o->tex) {
        texgpu = gpu + TROW * bpr;           /* 32-byte aligned: bpr is */
        texpitch = bpr / 2;
        volatile uint16 *tp = (volatile uint16 *)((uint8 *)base + TROW * bpr);
        for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) tp[y * texpitch + x] = texel(x, y);
        printf("texture at row %d, GPU address %08lx, pitch %lu texels\n", TROW,
               (unsigned long)texgpu, (unsigned long)texpitch);
        if (texgpu & 31) { printf("texture not 32-byte aligned\n"); IGraphics->UnlockBitMap(lock); IGraphics->FreeBitMap(bm); return 10; }
    }

    uint32 zgpu = 0, zpitch = 0;
    volatile uint16 *zp = NULL;
    if (o->ztest) {
        zgpu = (gpu + ZROW0 * bpr + 2047) & ~2047u;
        zpitch = bpr / 2;                    /* in 16-bit Z values */
        zp = (volatile uint16 *)((uint8 *)base + (zgpu - gpu));
        printf("Z buffer at GPU address %08lx, pitch %lu\n", (unsigned long)zgpu, (unsigned long)zpitch);
        if (zgpu - gpu + H * bpr > (uint32)ZROWS * bpr || (zpitch & 3)) {
            printf("Z buffer does not fit, or pitch not a multiple of 4\n");
            IGraphics->UnlockBitMap(lock); IGraphics->FreeBitMap(bm); return 10;
        }
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) zp[y * zpitch + x] = 0xffff;
    }

    volatile uint16 *px16 = (volatile uint16 *)base;
    volatile uint32 *px32 = (volatile uint32 *)base;
    uint32 pitch = b32 ? bpr / 4 : bpr / 2;  /* in target pixels */
    #define PX(x, y) (b32 ? px32[(y) * pitch + (x)] : (uint32)px16[(y) * pitch + (x)])
    const int hexw = b32 ? 8 : 4;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        if (b32) px32[y * pitch + x] = marker; else px16[y * pitch + x] = (uint16)marker;
    }

    cn = 0;
    if (o->addrtest) {
        /* ZB_ZPASS_ADDR: writing a dword address makes the ZB write ZB_ZPASS_DATA
           there. Target: row 8, x 8..9 of our bitmap, at the GPU address we
           assume (framebuffer_physical + aperture offset). */
        uint32 t = gpu + 8 * bpr + 16;
        R(0x4f58, 0x12345678);               /* ZB_ZPASS_DATA */
        R(0x4f5c, t);                        /* ZB_ZPASS_ADDR */
        R(0x4f18, 0x3);                      /* ZB_ZCACHE_CTLSTAT: flush + free */
        printf("ZPASS write of 12345678 to GPU address %08lx\n", (unsigned long)t);
        res->lock(d);
        res->submit(d, cbuf, cn);
        if (res->flush) res->flush(d);
        int idle = res->wait_idle(d);
        res->unlock(d);
        int changed = 0, fx = -1, fy = -1;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            if (PX(x, y) != marker) { if (!changed) { fx = x; fy = y; } changed++; }
        printf("wait_idle %d; pixels changed %d (first at %d,%d); row 8 x 8,9: %0*lx %0*lx\n",
               idle, changed, fx, fy, hexw, (unsigned long)PX(8, 8), hexw, (unsigned long)PX(9, 8));
        IGraphics->UnlockBitMap(lock);
        IGraphics->FreeBitMap(bm);
        return changed ? 0 : 5;
    }
    R(0x4e4c, 0xa);                          /* RB3D_DSTCACHE_CTLSTAT: flush + free */
    /* colour buffer */
    R(0x4e28, gpu);                          /* RB3D_COLOROFFSET0 */
    /* RB3D_COLORPITCH0: pitch, RGB565 (4) or ARGB8888 (6), endian swap CSWAP=n */
    R(0x4e38, pitch | ((uint32)(o->cswap & 3) << 19) | ((b32 ? 6u : 4u) << 21));
    R(0x4e00, 0);                            /* RB3D_CCTL */
    /* RB3D_BLENDCNTL: off, or src * GL_SRC_ALPHA + dst * GL_ONE_MINUS_SRC_ALPHA
       (add and clamp), reading the destination */
    R(0x4e04, o->blend ? (1u | (1u << 2) | (0u << 12) | (38u << 16) | (39u << 24)) : 0);
    R(0x4e08, 0);                            /* RB3D_ABLENDCNTL: not used (no SEPARATE_ALPHA) */
    R(0x4e0c, 0xf);                          /* RB3D_COLOR_CHANNEL_MASK: all */
    R(0x4e18, 0);                            /* RB3D_ROPCNTL */
    R(0x4e50, 0);                            /* RB3D_DITHER_CTL */
    /* no Z, stencil, fog, alpha test, textures */
    if (o->ztest) {
        /* 16-bit integer Z, linear, no hierarchical Z, compression or fast
           fill; depth from the scan converter's plane equation, Z test at
           the bottom of the pipe */
        R(0x4f18, 0x3);                      /* ZB_ZCACHE_CTLSTAT: flush + free */
        R(0x4f10, 0);                        /* ZB_FORMAT: 16-bit integer Z */
        R(0x4f14, 0);                        /* ZB_ZTOP: Z after the fog unit */
        R(0x4f1c, 0);                        /* ZB_BW_CNTL: nothing */
        R(0x4f20, zgpu);                     /* ZB_DEPTHOFFSET */
        R(0x4f24, zpitch);                   /* ZB_DEPTHPITCH: pitch, not tiled, no swap */
        R(0x4f60, 0);                        /* ZB_DEPTHXY_OFFSET */
        R(0x4f08, 0);                        /* ZB_STENCILREFMASK */
        R(0x4bd8, 0);                        /* FG_DEPTH_SRC: scan converter */
        R(0x42c0, fbits(o->zscale));         /* SU_DEPTH_SCALE */
        R(0x42c4, 0);                        /* SU_DEPTH_OFFSET */
        R(0x4f04, (uint32)(o->zfunc & 7));   /* ZB_ZSTENCILCNTL: ZFUNC */
        R(0x4f00, 0x6);                      /* ZB_CNTL: Z test and Z writes */
    } else {
    R(0x4f00, 0);                            /* ZB_CNTL */
    R(0x4f04, 0);                            /* ZB_ZSTENCILCNTL */
    }
    R(0x4bc0, 0);                            /* FG_FOG_BLEND */
    R(0x4bd4, 0);                            /* FG_ALPHA_FUNC */
    R(0x4104, 0);                            /* TX_ENABLE */
    /* geometry */
    R(0x4008, 0);                            /* GB_ENABLE */
    {   /* always (MSPOS kept as a no-op option): all samples at the pixel
           centre (6/12), bounding box distances 6. The power-on value 0 puts
           them on the pixel corner, and samples exactly on the quad's edges
           and diagonal then go missing. */
        R(0x4010, 0x66666666);               /* GB_MSPOS0 */
        R(0x4014, 0x06666666);               /* GB_MSPOS1 */
        R(0x4020, 0);                        /* GB_AA_CONFIG: no antialiasing */
    }
    /* GB_SELECT: W_SELECT (bit 4) picks 1/W or 1.0 for the rasterizer's
       perspective correction. 1.0 (0x10, linear in screen space) unless the
       vertices carry a real W (VIEWPORT, MATRIX) and NOPERSP is not given. */
    R(0x401c, o->vp && !o->nopersp ? 0u : 0x10u);
    R(0x4278, 0x3000a);                      /* GA_COLOR_CONTROL: gouraud rgb+a, provoking last */
    R(0x4288, 0);                            /* GA_POLY_MODE */
    R(0x428c, 0x5);                          /* GA_ROUND_MODE: nearest */
    R(0x4290, 0);                            /* GA_OFFSET */
    R(0x42b8, 0);                            /* SU_CULL_MODE: no culling */
    /* scissor and clip: exactly the bitmap, inclusive. The SC adds an offset
       (R5xx guide, "Alt_offset" 1440/1088 mode); on the RV350 it is 1440 for
       both x and y (found with SC=: y 1088 cut everything, 1440 works) */
    uint32 SCX = o->noofs ? 0 : 1440, SCY = o->noofs ? 0 : 1440;
    uint32 r_min = SCX | (SCY << 13), r_max = (SCX + W - 1) | ((SCY + H - 1) << 13);
    uint32 wide = 8191u | (8191u << 13);
    int sco = open || o->scopen, clo = open || o->clipopen;
    if (o->sc0 >= 0) { R(0x43e0, (uint32)o->sc0); R(0x43e4, (uint32)o->sc1); } else {
    R(0x43e0, sco ? 0 : r_min);              /* SC_SCISSOR0 */
    R(0x43e4, sco ? wide : r_max);           /* SC_SCISSOR1 */
    }
    R(0x43b0, clo ? 0 : r_min);              /* SC_CLIP_0_A */
    R(0x43b4, clo ? wide : r_max);           /* SC_CLIP_0_B */
    /* SC_EDGERULE: triangles L-in, R-out, HT-in, HB-out (5), like OpenGL's
       top-left rule, unless EDGE=n; after a power-on the diagonal of the fan
       was left out without an explicit rule */
    R(0x43a8, o->edge >= 0 ? (uint32)o->edge : 5u);
    R(0x43d0, 0xffff);                       /* SC_CLIP_RULE */
    R(0x43e8, 0xffffff);                     /* SC_SCREENDOOR: all samples */
    R(0x43a4, 0);                            /* SC_HYPERZ_EN */
    /* rasterizer: one colour, to pixel stack address 0 */
    if (o->tex) {
        /* one colour to pixel register 0, texture coordinate s,t,r,q to 1 */
        R(0x4300, 4u | (1u << 7));           /* RS_COUNT: IT_COUNT 4, IC_COUNT 1 */
        R(0x4304, 0);                        /* RS_INST_COUNT: 1 instruction */
        R(0x4310, (0u << 13) | (1u << 16) | (2u << 19) | (3u << 22)); /* RS_IP_0: tex ptr 0, s,t,r,q = C0..C3; colour ptr 0 */
        R(0x4330, (1u << 3) | (1u << 6) | (1u << 14)); /* RS_INST_0: tex 0 -> address 1, colour 0 -> address 0 */
    } else {
    R(0x4300, 1u << 7);                      /* RS_COUNT: IC_COUNT 1 */
    R(0x4304, 0);                            /* RS_INST_COUNT: 1 instruction */
    R(0x4310, (4u << 13) | (4u << 16) | (4u << 19) | (5u << 22)); /* RS_IP_0: colour ptr 0, RGBA */
    R(0x4330, 1u << 14);                     /* RS_INST_0: colour 0 -> address 0 */
    }
    if (o->tex && o->texdbg == 1) {
        /* TEXDBG=1: no texture unit at all; the pixel shader outputs the
           interpolated texture coordinate (r1) as the colour: rgb = (s, t, 0) */
        R(0x4104, 0);                        /* TX_ENABLE: none */
        R(0x4600, 0);                        /* US_CONFIG: no texture code */
        R(0x4604, 1);                        /* US_PIXSIZE: 2 registers */
        R(0x4608, 1u << 6);                  /* US_CODE_OFFSET: ALU size 1 */
        R(0x461c, 1u << 22);                 /* US_CODE_ADDR_3: ALU 0 (1), RGBA out */
        R(0x46c0, 1u | (7u << 26));          /* US_ALU_RGB_ADDR_0: src0 = r1, omask rgb */
        R(0x48c0, 0u | (21u << 7) | (20u << 14) | (1u << 30)); /* MAD src0.rgb, 1, 0 clamp */
        R(0x47c0, 1u | (1u << 24));          /* US_ALU_ALPHA_ADDR_0: src0 = r1, omask a */
        R(0x49c0, 17u | (17u << 7) | (16u << 14) | (1u << 30)); /* a = 1 */
    } else if (o->tex) {
        /* texture 0: 8x8 RGB565, point sampled, clamped to the last texel */
        R(0x4100, 0);                        /* TX_INVALTAGS */
        /* TX_FILTER0_0: clamp s,t,r to the last texel; mag/min point (1) or
           bilinear (2); no mip */
        uint32 flt = o->bilinear ? 2u : 1u;
        R(0x4400, 2u | (2u << 3) | (2u << 6) | (flt << 9) | (flt << 11));
        R(0x4440, 0);                        /* TX_FILTER1_0 */
        R(0x4480, (TW - 1) | ((TH - 1) << 11) | (1u << 31)); /* TX_FORMAT0_0: 8x8, 1 level, use TXPITCH */
        R(0x44c0, 6u | (5u << 9) | (2u << 12) | (1u << 15) | (0u << 18)); /* TX_FORMAT1_0: 5_6_5; a = 1, r = c2, g = c1, b = c0; 2D */
        R(0x4500, texpitch - 1);             /* TX_FORMAT2_0: pitch in texels - 1 */
        R(0x4540, texgpu);                   /* TX_OFFSET_0: linear, no swap */
        R(0x4104, 1);                        /* TX_ENABLE: map 0 */
        /* pixel shader: t = LD(r1); rgb = c0.rgb * t.rgb + 0, a = c0.a * t.a + 0 */
        R(0x4600, 1u << 3);                  /* US_CONFIG: level 3 only, texture code on */
        R(0x4604, 1);                        /* US_PIXSIZE: 2 registers */
        R(0x4608, (1u << 6) | (1u << 18));   /* US_CODE_OFFSET: ALU size 1, TEX size 1 */
        R(0x461c, 1u << 22);                 /* US_CODE_ADDR_3: ALU 0 (1), TEX 0 (1), RGBA out */
        R(0x4620, 1u | (1u << 6) | (0u << 11) | (1u << 15)); /* US_TEX_INST_0: LD r1 <- map 0 at r1 */
        R(0x46c0, 0u | (1u << 6) | (7u << 26)); /* US_ALU_RGB_ADDR_0: src0 = r0, src1 = r1, omask rgb */
        R(0x48c0, 0u | (4u << 7) | (20u << 14) | (1u << 30)); /* US_ALU_RGB_INST_0: MAD src0.rgb, src1.rgb, 0 clamp */
        R(0x47c0, 0u | (1u << 6) | (1u << 24)); /* US_ALU_ALPHA_ADDR_0: src0 = r0, src1 = r1, omask a */
        R(0x49c0, 9u | (10u << 7) | (16u << 14) | (1u << 30)); /* US_ALU_ALPHA_INST_0: MAD src0.a, src1.a, 0 */
    } else {
    /* pixel shader: rgb = c0.rgb * 1 + 0, a = c0.a * 1 + 0, to output */
    R(0x4600, 0);                            /* US_CONFIG: level 3 only, no texture code */
    R(0x4604, 0);                            /* US_PIXSIZE: 1 register */
    R(0x4608, o->code0 ? 0 : 1u << 6);       /* US_CODE_OFFSET: ALU size 1 (or 0 if minus-1) */
    R(0x461c, 1u << 22);                     /* US_CODE_ADDR_3: ALU 0, 1 instruction, RGBA out */
    R(0x46c0, 7u << 26);                     /* US_ALU_RGB_ADDR_0: src0 = 0, omask rgb */
    R(0x48c0, (o->konst ? 22u : 0u) | (21u << 7) | (20u << 14) | (1u << 30)); /* US_ALU_RGB_INST_0: MAD src0.rgb (or 0.5),1,0 clamp */
    R(0x47c0, 1u << 24);                     /* US_ALU_ALPHA_ADDR_0: src0 = 0, omask a */
    R(0x49c0, (o->konst ? 17u : 9u) | (17u << 7) | (16u << 14) | (1u << 30)); /* US_ALU_ALPHA_INST_0: MAD src0.a (or 1),1,0 */
    }
    /* US_OUT_FMT_0: C4_8 or C_6_5_6; the CB takes C0..C3 as B, G, R, A */
    R(0x46a4, (fmt565 ? 10u : 0u) | (3u << 8) | (2u << 10) | (1u << 12) | (0u << 14));
    R(0x46b4, 0);                            /* US_W_FMT */
    /* vertex unit: bypass, embedded vertices of 8 floats (xyzw, rgba) */
    R(0x2140, o->vs ? 0 : 1u << 8);          /* VAP_CNTL_STATUS: PVS_BYPASS (unless VS), no swap */
    if (o->vs) {
        /* a pass-through vertex shader (R5xx guide 7.5.9): two instructions,
           out[0] = in[0] + 0 (position), out[1] = in[1] + 0 (colour 0; the
           output memory is packed: position, then colours). Loaded into PVS
           code memory at 0 through VAP_PVS_VECTOR_INDX_REG / DATA_REG. */
        enum { VE_ADD = 3, DST_OUT = 2, SRC_IN = 1 };
        #define PVS_DST(op, type, off)  ((uint32)(op) | ((uint32)(type) << 8) | ((uint32)(off) << 13) | (0xfu << 20))
        #define PVS_SRC(type, off, sx, sy, sz, sw) ((uint32)(type) | ((uint32)(off) << 5) | \
                ((uint32)(sx) << 13) | ((uint32)(sy) << 16) | ((uint32)(sz) << 19) | ((uint32)(sw) << 22))
        /* (0,0,0,0) operands: all components forced to 0, but naming the same
           input vector as src0 (an instruction reading two different input
           vectors got in[0] for both: one input address per instruction?) */
        #define PVS_ZERO(off) PVS_SRC(SRC_IN, (off), 4, 4, 4, 4)
        int zoff = o->vsdbg == 4 ? 0 : o->colloc;
        const uint32 code[12] = {
            PVS_DST(VE_ADD, DST_OUT, 0), PVS_SRC(SRC_IN, 0, 0, 1, 2, 3), PVS_ZERO(0), PVS_ZERO(0),
            PVS_DST(VE_ADD, DST_OUT, 1), PVS_SRC(SRC_IN, o->colloc, 0, 1, 2, 3), PVS_ZERO(zoff), PVS_ZERO(zoff),
            /* TEX: out[2] = in[texloc] + 0, texture coordinate 0 */
            PVS_DST(VE_ADD, DST_OUT, 2), PVS_SRC(SRC_IN, o->texloc, 0, 1, 2, 3), PVS_ZERO(o->texloc), PVS_ZERO(o->texloc),
        };
        int ninst = o->tex ? 3 : 2;
        uint32 c2[24]; for (int i = 0; i < 12; i++) c2[i] = code[i];
        int posinst = 0;                     /* last instruction writing the position */
        if (o->matrix) {
            /* out[0].x..w = dot(in[0], c0..c3): VE_DOT_PRODUCT with one write
               enable each; src2 unused (forced 0, same input vector) */
            enum { VE_DP = 1, SRC_CONST = 2 };
            #define PVS_DSTM(op, type, off, we) ((uint32)(op) | ((uint32)(type) << 8) | ((uint32)(off) << 13) | ((uint32)(we) << 20))
            uint32 mc[24];
            int k = 0;
            for (int r = 0; r < 4; r++) {
                mc[k++] = PVS_DSTM(VE_DP, DST_OUT, 0, 1u << r);
                mc[k++] = PVS_SRC(SRC_IN, 0, 0, 1, 2, 3);
                mc[k++] = PVS_SRC(SRC_CONST, r, 0, 1, 2, 3);
                mc[k++] = PVS_ZERO(0);
            }
            for (int i = 4; i < (o->tex ? 12 : 8); i++) mc[k++] = code[i];   /* colour (, texture) */
            for (int i = 0; i < k; i++) c2[i] = mc[i];
            ninst = k / 4;
            posinst = 3;
        }
        /* VSDBG=1: colour = constant (1,0,1,1); 2: colour written to out[2] as well */
        if (o->vsdbg == 1) c2[5] = PVS_SRC(SRC_IN, o->colloc, 5, 4, 5, 5);
        if (o->vsdbg == 2) c2[4] = PVS_DST(VE_ADD, DST_OUT, 2);
        /* 4: zero operands of the colour instruction name in[0] (the old way) */
        /* 3: the stream puts position in vector 1 and colour in vector 0 */
        if (o->vsdbg == 3) { c2[1] = PVS_SRC(SRC_IN, 1, 0, 1, 2, 3); c2[2] = c2[3] = PVS_ZERO(1);
                             c2[5] = PVS_SRC(SRC_IN, 0, 0, 1, 2, 3); c2[6] = c2[7] = PVS_ZERO(0); }
        R(0x2080, 10u | (5u << 4) | (2u << 8) | (12u << 18)); /* VAP_CNTL: 10 slots, 5 controllers, 2 FPUs */
        R(0x2284, 0);                        /* VAP_PVS_STATE_FLUSH_REG: before new code */
        R(0x2200, 0);                        /* VAP_PVS_VECTOR_INDX_REG: code at 0 */
        for (int i = 0; i < 4 * ninst; i++) R(0x2204, c2[i]); /* VAP_PVS_VECTOR_DATA_REG */
        R(0x22d0, 0u | ((uint32)posinst << 10) | ((uint32)(ninst - 1) << 20)); /* VAP_PVS_CODE_CNTL_0: first 0, xyzw valid, last */
        R(0x22d8, (uint32)(ninst - 1));      /* VAP_PVS_CODE_CNTL_1: last input use */
        if (o->matrix) {
            /* the matrix rows as constants 0-3; R300 constant memory starts at
               vector 512 (R5xx guide 7.4.10: PVS_CONST_START "R300 512") */
            float M[4][4];
            build_matrix(o->matrix, M);
            R(0x2200, 512);                  /* VAP_PVS_VECTOR_INDX_REG */
            for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) R(0x2204, fbits(M[r][c]));
            R(0x22d4, 0u | (3u << 16));      /* VAP_PVS_CONST_CNTL: base 0, max address 3 */
        } else
        R(0x22d4, 0);                        /* VAP_PVS_CONST_CNTL: no constants */
    }
    if (o->vapcntl && !o->vs) {
        /* R5xx guide 7.4.2: PVS_NUM_SLOTS should be 10 (POR); VF_MAX_VTX_NUM 12 */
        R(0x2080, 10u | (4u << 4) | (2u << 8) | (12u << 18)); /* VAP_CNTL */
        R(0x4274, 0x3);                      /* GA_ENHANCE: deadlock control, fast sync */
        R(0x2180, 0);                        /* VAP_VTX_STATE_CNTL */
        R(0x2284, 0);                        /* VAP_PVS_STATE_FLUSH_REG */
    }
    if (o->vp) {
        /* VIEWPORT: vertices in GL clip coordinates; NDC -1..1 maps onto the
           64x64 bitmap with y up: x = ndc_x * 32 + 32, y = ndc_y * -32 + 32,
           z = ndc_z * 0.5 + 0.5. The setup unit divides by W (XY_FMT, Z_FMT
           off) and computes 1/W itself (W0_FMT on). */
        R(0x20b0, 0x3fu | (1u << 10));       /* VAP_VTE_CNTL: scale and offset for x, y, z; W0 is W */
        R(0x2098, fbits(W / 2.0f));          /* VAP_VPORT_XSCALE */
        R(0x209c, fbits(W / 2.0f));          /* VAP_VPORT_XOFFSET */
        R(0x20a0, fbits(-H / 2.0f));         /* VAP_VPORT_YSCALE */
        R(0x20a4, fbits(H / 2.0f));          /* VAP_VPORT_YOFFSET */
        R(0x20a8, fbits(0.5f));              /* VAP_VPORT_ZSCALE */
        R(0x20ac, fbits(0.5f));              /* VAP_VPORT_ZOFFSET */
    } else {
    R(0x20b0, (1u << 8) | (1u << 9));        /* VAP_VTE_CNTL: no viewport, xy and z final */
    }
    if (o->clipz) {
        /* clipping on against the GL clip volume, no guard band (1.0) */
        R(0x2284, 0);                        /* VAP_PVS_STATE_FLUSH_REG: the VAP_GB_* are single-buffered */
        R(0x2220, fbits(1.0f));              /* VAP_GB_VERT_CLIP_ADJ */
        R(0x2224, fbits(1.0f));              /* VAP_GB_VERT_DISC_ADJ */
        R(0x2228, fbits(1.0f));              /* VAP_GB_HORZ_CLIP_ADJ */
        R(0x222c, fbits(1.0f));              /* VAP_GB_HORZ_DISC_ADJ */
        R(0x221c, 0);                        /* VAP_CLIP_CNTL: clipping on, no user planes */
    } else {
    R(0x221c, 1u << 16);                     /* VAP_CLIP_CNTL: no clipping */
    }
    R(0x2090, 0x3);                          /* VAP_OUT_VTX_FMT_0: position, colour 0 */
    R(0x2094, o->tex ? 4 : 0);               /* VAP_OUT_VTX_FMT_1: texture 0 with 4 components, or none */
    const int nf = o->tex ? 12 : 8;          /* floats per vertex: xyzw, rgba (, strq) */
    R(0x20b4, (uint32)nf);                   /* VAP_VTX_SIZE */
    if (o->vs && o->vsdbg == 3)
        R(0x2150, 3u | (1u << 8) | (3u << 16) | (0u << 24) | (1u << 29)); /* position -> 1, colour -> 0 */
    else
    R(0x2150, 3u | (3u << 16) | ((uint32)o->colloc << 24) | (o->tex ? 0 : 1u << 29)); /* VAP_PROG_STREAM_CNTL_0: float4 -> 0, float4 -> colloc (, last) */
    R(0x21e0, 0xf688f688);                   /* VAP_PROG_STREAM_CNTL_EXT_0: xyzw, all written */
    if (o->tex) {
        R(0x2154, 3u | ((uint32)o->texloc << 8) | (1u << 13)); /* VAP_PROG_STREAM_CNTL_1: float4 -> texloc, last */
        R(0x21e4, 0xf688);                   /* VAP_PROG_STREAM_CNTL_EXT_1 */
    }
    R(0x21dc, 0);                            /* VAP_PSC_SGN_NORM_CNTL */

    /* the quad, as a triangle fan (or a list of two triangles) */
    /* vertex colours: one flat colour, or (GOURAUD) red, green, blue, white
       at the corners; alpha 0.5 when blending */
    const float va = o->blend ? 0.5f : 1.0f;
    float vc[4][4] = { { 1, 0.5f, 0.25f, va }, { 1, 0.5f, 0.25f, va },
                       { 1, 0.5f, 0.25f, va }, { 1, 0.5f, 0.25f, va } };
    if (o->tex) for (int i = 0; i < 4; i++) vc[i][0] = vc[i][1] = vc[i][2] = 1.0f;
    if (o->gouraud) {
        static const float gc[4][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 1, 1 } };
        for (int i = 0; i < 4; i++) for (int c = 0; c < 3; c++) vc[i][c] = gc[i][c];
    }
    static const int fan[4] = { 0, 1, 2, 3 }, lst[6] = { 0, 1, 2, 0, 2, 3 };
    const int *ord = o->list ? lst : fan;
    int nv = o->list ? 6 : 4;
    const float vx[4] = { X0, X1, X1, X0 }, vy[4] = { Y0, Y0, Y1, Y1 };
    uint32 vf = (o->list ? 4u : 5u) | (3u << 4) | ((uint32)nv << 16); /* VAP_VF_CNTL: vertex data */
    static const float ts[4] = { 0, 1, 1, 0 }, tt[4] = { 0, 0, 1, 1 };
    /* MATRIX: object-space corners, and where the model expects them on the
       bitmap (window x, y and 1/w for perspective-correct interpolation) */
    static const float ox[4] = { -1, 1, 1, -1 }, oy[4] = { 1, 1, -1, -1 };
    float mwx[4], mwy[4], miw[4];
    if (o->matrix) {
        float M[4][4];
        build_matrix(o->matrix, M);
        for (int i = 0; i < 4; i++) {
            float c[4];
            for (int r = 0; r < 4; r++) c[r] = M[r][0] * ox[i] + M[r][1] * oy[i] + M[r][3];
            mwx[i] = c[0] / c[3] * (W / 2.0f) + W / 2.0f;
            mwy[i] = -c[1] / c[3] * (H / 2.0f) + H / 2.0f;
            miw[i] = 1.0f / c[3];
            printf("vertex %d: window %.2f, %.2f, w %.3f\n", i, mwx[i], mwy[i], c[3]);
        }
    }
    /* ZTEST: the second quad, flat blue */
    float vc2[4] = { 0, 0, 1, va };
    for (int pass = 0; pass <= o->ztest; pass++) {
    if (o->direct) {
        R(0x2084, vf);                       /* VAP_VF_CNTL: trigger */
    } else {
        cbuf[cn++] = PKT3(0x35, 1 + nv * nf);
        cbuf[cn++] = vf;
    }
    for (int k = 0; k < nv; k++) {
        int i = ord[k];
        float pos[4] = { vx[i], vy[i], 0.0f, 1.0f };
        if (o->matrix) {
            pos[0] = ox[i]; pos[1] = oy[i]; pos[2] = 0.0f; pos[3] = 1.0f;
        } else if (o->vp) {
            /* window -> GL clip coordinates; CLIPZ: z from -0.5 (left) to 3 (right) */
            float w = o->wscale > 0 ? o->wscale : 1.0f;
            float nz = o->zramp ? (vx[i] == X0 ? -0.5f : 3.0f) : 0.0f;
            /* ZTEST: window z 0.25 -> 0.75 (first quad), 0.5 (second) */
            if (o->ztest) nz = pass ? 0.0f : (vx[i] == X0 ? -0.5f : 0.5f);
            pos[0] = (vx[i] - W / 2.0f) / (W / 2.0f) * w;
            pos[1] = (H / 2.0f - vy[i]) / (H / 2.0f) * w;
            pos[2] = nz * w;
            pos[3] = w;
        }
        const float *col = pass ? vc2 : vc[i];
        uint32 v[12] = { fbits(pos[0]), fbits(pos[1]), fbits(pos[2]), fbits(pos[3]),
                         fbits(col[0]), fbits(col[1]), fbits(col[2]), fbits(col[3]),
                         fbits(ts[i]), fbits(tt[i]), fbits(0.0f), fbits(1.0f) };
        for (int j = 0; j < nf; j++) {
            if (o->direct) R(0x2000, v[j]);  /* VAP_PORT_DATA0 */
            else cbuf[cn++] = v[j];
        }
    }
    }
    R(0x4e4c, 0xa);                          /* flush + free the colour cache */
    if (o->ztest) R(0x4f18, 0x3);            /* flush + free the Z cache */
    printf("submitting %d dwords\n", cn);

    res->lock(d);
    if (o->reset) {
        /* R5xx guide 10.4.1, resetting the 3D pipe, by PIO: idle, GB_TILE_CONFIG
           (tiling on, PIPE_COUNT 0 = RV350, 16-pixel tiles), idle,
           GA_SOFT_RESET 0x200, wait > 1 ms, idle */
        int i0 = res->wait_idle(d);
        RADEON_DEV_WRITE(d, 0x4018, 0x11);   /* GB_TILE_CONFIG */
        int i1 = res->wait_idle(d);
        RADEON_DEV_WRITE(d, 0x429c, 0x200);  /* GA_SOFT_RESET */
        IDOS->Delay(2);
        int i2 = res->wait_idle(d);
        printf("pipe reset: wait_idle %d %d %d\n", i0, i1, i2);
    }
    void *st = NULL;
    if (use_state && res->alloc_3d_state) {
        st = res->alloc_3d_state(d);
        printf("alloc_3d_state -> %p\n", st);
        if (st) res->set_3d_state(d, st);
    }
    res->submit(d, cbuf, cn);
    if (res->flush) res->flush(d);
    int idle = res->wait_idle(d);
    res->unlock(d);
    if (st) res->free_3d_state(d, st);
    printf("wait_idle %d; RB3D_COLOROFFSET0 %08lx, RB3D_COLORPITCH0 %08lx\n", idle,
           (unsigned long)RADEON_DEV_READ(d, 0x4e28), (unsigned long)RADEON_DEV_READ(d, 0x4e38));

    int inside = 0, outside_changed = 0;
    uint32 first = PX((X0 + X1) / 2, (Y0 + Y1) / 2);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        uint32 v = PX(x, y);
        int in = x >= X0 && x < X1 && y >= Y0 && y < Y1;
        if (in && v != marker) inside++;
        if (!in && v != marker) outside_changed++;
    }
    printf("centre pixel %0*lx; inside changed %d of %d; outside changed %d\n",
           hexw, (unsigned long)first, inside, (X1 - X0) * (Y1 - Y0), outside_changed);
    for (int y = Y0 - 1; y <= Y0 + 1; y++)
        printf("  row %d: %0*lx %0*lx %0*lx\n", y, hexw, (unsigned long)PX(X0 - 1, y),
               hexw, (unsigned long)PX(X0, y), hexw, (unsigned long)PX(X0 + 1, y));

    if (o->dump)
        for (int y = Y0 - 2; y < Y1 + 2; y++) {
            printf("%2d:", y);
            for (int x = X0 - 2; x < X1 + 2; x++) printf(" %0*lx", hexw, (unsigned long)PX(x, y));
            printf("\n");
        }
    /* expected colour of each pixel: interpolate at the pixel centre within
       its triangle of the fan (0,1,2 above the diagonal, 0,2,3 below), blend,
       compare channel by channel in RGB565 units */
    if (o->matrix) {
        /* general model: coverage of the projected quad with a 0.6 pixel
           margin along its edges; inside, the fan triangle (0,1,2) or (0,2,3)
           by the side of the 0-2 diagonal; attributes interpolated
           perspective-correctly (mode 0) or linearly in screen space (1) */
        const int mx[3] = { b32 ? 255 : 31, b32 ? 255 : 63, b32 ? 255 : 31 };
        const int t8 = o->bilinear ? 5 : 2;
        const int tol[3] = { b32 ? t8 : 1, b32 ? t8 : 2, b32 ? t8 : 1 };
        int dg[3]; decode_px(marker, b32, dg);
        float dst[3] = { (float)dg[0] / mx[0], (float)dg[1] / mx[1], (float)dg[2] / mx[2] };
        float area = 0;
        for (int i = 0; i < 4; i++) area += mwx[i] * mwy[(i + 1) & 3] - mwx[(i + 1) & 3] * mwy[i];
        float orient = area > 0 ? 1.0f : -1.0f;
        int pass0 = 0;
        for (int mode = 0; mode < 2; mode++) {
            int me[3] = { 0, 0, 0 }, nbad = 0, leak = 0, drawn = 0, checked = 0, fx = -1, fy = -1;
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
                float cx = x + 0.5f, cy = y + 0.5f, dmin = 1e9f;
                for (int i = 0; i < 4; i++) {
                    int j = (i + 1) & 3;
                    float ex = mwx[j] - mwx[i], ey = mwy[j] - mwy[i];
                    float dd = orient * (ex * (cy - mwy[i]) - ey * (cx - mwx[i])) / sqrtf(ex * ex + ey * ey);
                    if (dd < dmin) dmin = dd;
                }
                uint32 v = PX(x, y);
                if (v != marker) drawn++;
                if (dmin < -0.6f) { if (v != marker) { if (!leak++ && !nbad) { fx = x; fy = y; } } continue; }
                if (dmin < 0.6f) continue;
                checked++;
                float sd = (mwx[2] - mwx[0]) * (cy - mwy[0]) - (mwy[2] - mwy[0]) * (cx - mwx[0]);
                float s1 = (mwx[2] - mwx[0]) * (mwy[1] - mwy[0]) - (mwy[2] - mwy[0]) * (mwx[1] - mwx[0]);
                int i0 = 0, i1 = (sd > 0) == (s1 > 0) ? 1 : 3, i2 = 2;
                float x0 = mwx[i0], y0 = mwy[i0], x1 = mwx[i1], y1 = mwy[i1], x2 = mwx[i2], y2 = mwy[i2];
                float den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
                float l[3];
                l[0] = ((y1 - y2) * (cx - x2) + (x2 - x1) * (cy - y2)) / den;
                l[1] = ((y2 - y0) * (cx - x2) + (x0 - x2) * (cy - y2)) / den;
                l[2] = 1.0f - l[0] - l[1];
                int iv[3] = { i0, i1, i2 };
                if (mode == 0) {
                    float sum = 0;
                    for (int k = 0; k < 3; k++) { l[k] *= miw[iv[k]]; sum += l[k]; }
                    for (int k = 0; k < 3; k++) l[k] /= sum;
                }
                float col[4] = { 0, 0, 0, 0 }, ss = 0, tq = 0;
                for (int k = 0; k < 3; k++) {
                    for (int c = 0; c < 4; c++) col[c] += l[k] * vc[iv[k]][c];
                    ss += l[k] * ts[iv[k]]; tq += l[k] * tt[iv[k]];
                }
                float tc[3] = { 1, 1, 1 };
                if (o->tex && o->texdbg == 1) { col[0] = ss; col[1] = tq; col[2] = 0; }
                else if (o->tex) sample_tex(ss, tq, o->bilinear, tc);
                int got[3], badpx = 0;
                decode_px(v, b32, got);
                for (int c = 0; c < 3; c++) {
                    float e = col[c] * tc[c];
                    if (o->blend) e = e * col[3] + dst[c] * (1.0f - col[3]);
                    if (e < 0) e = 0;
                    if (e > 1) e = 1;
                    int want = (int)(e * mx[c] + 0.5f);
                    int dd = got[c] > want ? got[c] - want : want - got[c];
                    if (dd > me[c]) me[c] = dd;
                    if (dd > tol[c]) badpx = 1;
                }
                if (badpx && !nbad++ && !leak) { fx = x; fy = y; }
            }
            printf("%s model: %d pixels drawn, %d checked inside; max error r %d g %d b %d; "
                   "%d off; %d drawn outside", mode ? "linear" : "perspective", drawn, checked,
                   me[0], me[1], me[2], nbad, leak);
            if (nbad || leak) printf(" (first at %d,%d)", fx, fy);
            printf("\n");
            if (mode == 0) pass0 = !nbad && !leak && checked;
        }
        IGraphics->UnlockBitMap(lock);
        IGraphics->FreeBitMap(bm);
        return pass0 ? 0 : 5;
    }
    int maxerr[3] = { 0, 0, 0 }, bad = 0, wx = -1, wy = -1, leaked = 0;
    /* CLIPZ: z = -0.5 + 3.5 s crosses the far plane (1) at s = 1.5 / 3.5 */
    float xclip = X0 + (X1 - X0) * (1.5f / 3.5f);
    for (int y = Y0; y < Y1; y++) for (int x = X0; x < X1; x++) {
        float cx = x + 0.5f, cy = y + 0.5f;
        if (o->clipz && cx > xclip - 1.0f) {
            /* beyond the far plane: must be untouched (within 1 pixel: either) */
            if (cx > xclip + 1.0f && PX(x, y) != marker) { if (!leaked++ && !bad) { wx = x; wy = y; } }
            continue;
        }
        /* ZTEST: the first quad's window z at the pixel centre, and whether
           the blue quad (z 0.5) passes ZFUNC against it */
        float z1 = 0.25f + 0.5f * (cx - X0) / (X1 - X0);
        int ztfirst = 1, ztwin = 0;
        if (o->ztest) {
            ztfirst = zcmp(o->zfunc, z1, 1.0f);              /* against the clear value */
            ztwin = zcmp(o->zfunc, 0.5f, ztfirst ? z1 : 1.0f);
        }
        int t1 = (cy - Y0) <= (cx - X0) ? 1 : 3;      /* second vertex of the triangle */
        int i0 = 0, i1 = t1, i2 = 2;
        float x0 = vx[i0], y0 = vy[i0], x1 = vx[i1], y1 = vy[i1], x2 = vx[i2], y2 = vy[i2];
        float den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
        float l0 = ((y1 - y2) * (cx - x2) + (x2 - x1) * (cy - y2)) / den;
        float l1 = ((y2 - y0) * (cx - x2) + (x0 - x2) * (cy - y2)) / den;
        float l2 = 1.0f - l0 - l1;
        float e[3];
        /* target units: 31/63/31 or 255; tolerance 1 (green 2) or 2 */
        const int mx[3] = { b32 ? 255 : 31, b32 ? 255 : 63, b32 ? 255 : 31 };
        /* bilinear into ARGB8888: up to 4/255 off between texels of 0 and 255,
           in a pattern that follows the two triangles (sub-texel precision of
           the interpolated coordinate / filter weights, about 1/64) */
        const int t8 = o->bilinear ? 5 : 2;
        const int tol[3] = { b32 ? t8 : 1, b32 ? t8 : 2, b32 ? t8 : 1 };
        int dg[3]; decode_px(marker, b32, dg);
        float dst[3] = { (float)dg[0] / mx[0], (float)dg[1] / mx[1], (float)dg[2] / mx[2] };
        for (int c = 0; c < 3; c++) {
            float sc = l0 * vc[i0][c] + l1 * vc[i1][c] + l2 * vc[i2][c];
            if (o->konst) sc = 0.5f;                  /* CONST: grey from the shader */
            if (o->tex && o->texdbg == 1) {
                /* the coordinate itself: r = s, g = t, b = 0 (z of strq) */
                float tco[3] = { (cx - X0) / (X1 - X0), (cy - Y0) / (Y1 - Y0), 0 };
                sc = tco[c];
            } else if (o->tex) {
                /* sampled at the pixel centre: s = (x - X0 + 0.5) / 32 */
                float tc[3];
                sample_tex((cx - X0) / (X1 - X0), (cy - Y0) / (Y1 - Y0), o->bilinear, tc);
                sc *= tc[c];
            }
            float al = l0 * vc[i0][3] + l1 * vc[i1][3] + l2 * vc[i2][3];
            e[c] = o->blend ? sc * al + dst[c] * (1.0f - al) : sc;
            if (!ztfirst) e[c] = dst[c];                     /* first quad failed */
            if (ztwin) {
                /* the blue quad passed the Z test: over the first one */
                float s2 = vc2[c];
                if (o->tex && o->texdbg != 1) {
                    float tc[3];
                    sample_tex((cx - X0) / (X1 - X0), (cy - Y0) / (Y1 - Y0), o->bilinear, tc);
                    s2 *= tc[c];
                }
                e[c] = o->blend ? s2 * vc2[3] + e[c] * (1.0f - vc2[3]) : s2;
            }
            if (e[c] < 0) e[c] = 0;
            if (e[c] > 1) e[c] = 1;
        }
        int got[3];
        decode_px(PX(x, y), b32, got);
        int want[3] = { (int)(e[0] * mx[0] + 0.5f), (int)(e[1] * mx[1] + 0.5f), (int)(e[2] * mx[2] + 0.5f) };
        int badpx = 0;
        for (int c = 0; c < 3; c++) {
            int d = got[c] > want[c] ? got[c] - want[c] : want[c] - got[c];
            if (d > maxerr[c]) { maxerr[c] = d; }
            if (d > tol[c]) badpx = 1;
        }
        if (badpx && !bad++) { wx = x; wy = y; }
    }
    if (o->clipz) printf("clipping: far plane at x = %.2f; %d pixels drawn beyond it\n", xclip, leaked);
    if (o->ztest) {
        /* Z read back: outside the quad 0xffff; inside, the winner's z (the
           first quad wherever the blue one failed) times 65535. The values
           are compared as read and byte-swapped. */
        int zerr[2] = { 0, 0 }, zbad[2] = { 0, 0 }, zfx[2] = { -1, -1 }, zfy[2] = { -1, -1 };
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            float cx = x + 0.5f;
            int in = x >= X0 && x < X1 && y >= Y0 && y < Y1;
            float z1 = 0.25f + 0.5f * (cx - X0) / (X1 - X0);
            int firstpass = zcmp(o->zfunc, z1, 1.0f);
            int win = zcmp(o->zfunc, 0.5f, firstpass ? z1 : 1.0f);
            int want = !in ? 0xffff : win ? 32768 : firstpass ? (int)(z1 * 65535.0f + 0.5f) : 0xffff;
            uint16 v = zp[y * zpitch + x];
            uint16 vs = (uint16)((v << 8) | (v >> 8));
            int got[2] = { v, vs };
            for (int k = 0; k < 2; k++) {
                int dz = got[k] > want ? got[k] - want : want - got[k];
                if (in && dz > zerr[k]) zerr[k] = dz;
                if (dz > 16 && !zbad[k]++) { zfx[k] = x; zfy[k] = y; }
            }
        }
        printf("Z buffer: as read: max error %d, %d off by more than 16 (first at %d,%d)\n",
               zerr[0], zbad[0], zfx[0], zfy[0]);
        printf("          swapped: max error %d, %d off by more than 16 (first at %d,%d)\n",
               zerr[1], zbad[1], zfx[1], zfy[1]);
        printf("          row %d, x %d %d %d %d %d %d:", (Y0 + Y1) / 2, X0 - 1, X0, X0 + 8, 31, 32, X1 - 1);
        const int sx[6] = { X0 - 1, X0, X0 + 8, 31, 32, X1 - 1 };
        for (int k = 0; k < 6; k++) printf(" %04x", (unsigned)zp[((Y0 + Y1) / 2) * zpitch + sx[k]]);
        printf("\n");
        if (zbad[0] && zbad[1]) bad++;
    }
    bad += leaked;
    printf("expected colours: max error r %d g %d b %d (of %s); %d pixels off by more than %s",
           maxerr[0], maxerr[1], maxerr[2], b32 ? "255" : "31/63/31", bad, b32 ? (o->bilinear ? "5" : "2") : "1 (g 2)");
    if (bad) printf(", first at %d,%d", wx, wy);
    printf("\n");
    printf("corners: %0*lx %0*lx %0*lx %0*lx\n", hexw, (unsigned long)PX(X0, Y0), hexw, (unsigned long)PX(X1 - 1, Y0),
           hexw, (unsigned long)PX(X1 - 1, Y1 - 1), hexw, (unsigned long)PX(X0, Y1 - 1));
    #undef PX
    /* ZTEST: every pixel is modelled, an empty quad can be right (ZFUNC never) */
    if (!bad && (inside || o->ztest)) { IGraphics->UnlockBitMap(lock); IGraphics->FreeBitMap(bm); return 0; }
    IGraphics->UnlockBitMap(lock);
    IGraphics->FreeBitMap(bm);
    return 5;
}

int main(int argc, char **argv)
{
    struct RadeonCPRes *res = (struct RadeonCPRes *)IExec->OpenResource(RADEONCPRESNAME);
    if (!res) {
        printf("radeoncp.resource not found\n");
        return 10;
    }
    radeon_dev d = res->open(NULL);
    if (!d) {
        printf("radeoncp open failed\n");
        return 10;
    }
    printf("radeoncp.resource v%lu: class %d, chip %d\n", (unsigned long)res->Version,
           res->getclass(d), res->getchip(d));
    printf("registers %p, framebuffer %p (physical %p)\n",
           d->registers, d->framebuffer, d->framebuffer_physical);

    if (argc > 1 && strcasecmp(argv[1], "CLEARTEST") == 0) {
        struct copts o = { 0 };
        o.edge = -1; o.sc0 = -1;
        o.colloc = 2;                        /* bypass: position 0, colour 0 = vector 2 */
        o.zfunc = 1; o.zscale = 16777215.0f;
        for (int i = 2; i < argc; i++) {
            if (!strcasecmp(argv[i], "OPEN")) o.open = 1;
            if (!strcasecmp(argv[i], "FMT565")) o.fmt565 = 1;
            if (!strcasecmp(argv[i], "STATE")) o.use_state = 1;
            if (!strcasecmp(argv[i], "VAPCNTL")) o.vapcntl = 1;
            if (!strcasecmp(argv[i], "CODE0")) o.code0 = 1;
            if (!strcasecmp(argv[i], "LIST")) o.list = 1;
            if (!strcasecmp(argv[i], "DIRECT")) o.direct = 1;
            if (!strcasecmp(argv[i], "ADDR")) o.addrtest = 1;
            if (!strcasecmp(argv[i], "MSPOS")) o.mspos = 1;
            if (!strcasecmp(argv[i], "RESET")) o.reset = 1;
            if (!strcasecmp(argv[i], "PIXELS")) o.dump = 1;
            if (!strcasecmp(argv[i], "CONST")) o.konst = 1;
            if (!strcasecmp(argv[i], "SCOPEN")) o.scopen = 1;
            if (!strcasecmp(argv[i], "CLIPOPEN")) o.clipopen = 1;
            if (!strcasecmp(argv[i], "NOOFS")) o.noofs = 1;
            if (!strcasecmp(argv[i], "GOURAUD")) o.gouraud = 1;
            if (!strcasecmp(argv[i], "BLEND")) o.blend = 1;
            if (!strcasecmp(argv[i], "VS")) { o.vs = 1; o.colloc = 1; }
            if (!strcasecmp(argv[i], "TEX")) o.tex = 1;
            if (!strcasecmp(argv[i], "NOPERSP")) o.nopersp = 1;
            if (!strcasecmp(argv[i], "ZTEST")) { o.ztest = 1; o.vp = 1; }
            if (!strncasecmp(argv[i], "ZFUNC=", 6)) o.zfunc = atoi(argv[i] + 6) & 7;
            if (!strncasecmp(argv[i], "ZSCALE=", 7)) o.zscale = (float)atof(argv[i] + 7);
            if (!strncasecmp(argv[i], "MATRIX=", 7)) { o.matrix = atoi(argv[i] + 7); o.vs = 1; o.colloc = 1; o.vp = 1; }
            if (!strcasecmp(argv[i], "B32")) o.b32 = 1;
            if (!strcasecmp(argv[i], "BILINEAR")) o.bilinear = 1;
            if (!strncasecmp(argv[i], "CSWAP=", 6)) o.cswap = atoi(argv[i] + 6) & 3;
            if (!strcasecmp(argv[i], "VIEWPORT")) o.vp = 1;
            if (!strcasecmp(argv[i], "CLIPZ")) { o.clipz = 1; o.zramp = 1; o.vp = 1; }
            if (!strcasecmp(argv[i], "ZRAMP")) { o.zramp = 1; o.vp = 1; }   /* the CLIPZ quad, clipping off */
            if (!strncasecmp(argv[i], "WSCALE=", 7)) o.wscale = (float)atof(argv[i] + 7);
            if (!strncasecmp(argv[i], "TEXLOC=", 7)) o.texloc = atoi(argv[i] + 7) & 31;
            if (!strncasecmp(argv[i], "TEXDBG=", 7)) o.texdbg = atoi(argv[i] + 7);
            if (!strncasecmp(argv[i], "VSDBG=", 6)) o.vsdbg = atoi(argv[i] + 6);
            if (!strncasecmp(argv[i], "SC=", 3)) {   /* SC=x0,y0,x1,y1 */
                unsigned a, b, c, e;
                if (sscanf(argv[i] + 3, "%u,%u,%u,%u", &a, &b, &c, &e) == 4) {
                    o.sc0 = a | (b << 13); o.sc1 = c | (e << 13);
                }
            }
            if (!strncasecmp(argv[i], "EDGE=", 5)) o.edge = (int)strtoul(argv[i] + 5, NULL, 0);
            if (!strncasecmp(argv[i], "COL=", 4)) o.colloc = atoi(argv[i] + 4) & 31;
        }
        if (o.ztest && (o.matrix || o.zramp || o.addrtest)) { printf("ZTEST does not go with MATRIX, CLIPZ, ZRAMP or ADDR\n"); res->close(d); return 10; }
        if (o.tex && !o.texloc) o.texloc = o.vs ? 2 : 6;   /* bypass: texture 0 is GA input 6 */
        int rc = clear_test(res, d, &o);
        res->close(d);
        return rc;
    }
    if (argc > 1 && (strcasecmp(argv[1], "WRITETEST") == 0 || strcasecmp(argv[1], "SIZETEST") == 0)) {
        int rc = write_test(res, d, strcasecmp(argv[1], "SIZETEST") == 0 ? 2 : 0);
        res->close(d);
        return rc;
    }

    uint32 rb_base = RADEON_DEV_READ(d, CP_RB_BASE);
    uint32 rb_cntl = RADEON_DEV_READ(d, CP_RB_CNTL);
    uint32 rptr    = RADEON_DEV_READ(d, CP_RB_RPTR);
    uint32 wptr    = RADEON_DEV_READ(d, CP_RB_WPTR);
    uint32 csq     = RADEON_DEV_READ(d, CP_CSQ_CNTL);
    printf("CP_RB_BASE      %08lx\n", (unsigned long)rb_base);
    printf("CP_RB_CNTL      %08lx  size %lu dwords, swap %s, no-rptr-update %lu\n",
           (unsigned long)rb_cntl,
           (unsigned long)(1ul << (((rb_cntl & 0x3f) < 2 ? 2 : (rb_cntl & 0x3f)) + 1)),
           swap_name((rb_cntl >> 16) & 3), (unsigned long)((rb_cntl >> 27) & 1));
    printf("CP_RB_RPTR_ADDR %08lx\n", (unsigned long)RADEON_DEV_READ(d, CP_RB_RPTR_ADDR));
    printf("CP_RB_RPTR      %08lx\n", (unsigned long)rptr);
    printf("CP_RB_WPTR      %08lx\n", (unsigned long)wptr);
    printf("CP_IB_BASE      %08lx  bufsz %08lx\n", (unsigned long)RADEON_DEV_READ(d, CP_IB_BASE),
           (unsigned long)RADEON_DEV_READ(d, CP_IB_BUFSZ));
    printf("CP_CSQ_CNTL     %08lx  %s\n", (unsigned long)csq, csq_mode(csq >> 28));
    printf("CP_ME_CNTL      %08lx\n", (unsigned long)RADEON_DEV_READ(d, CP_ME_CNTL));
    printf("CP_STAT         %08lx\n", (unsigned long)RADEON_DEV_READ(d, CP_STAT));

    /* The ring in VRAM? Then it can be read through the framebuffer aperture,
       assuming the GPU sees VRAM at the aperture's physical address. */
    uint32 fbphys = (uint32)d->framebuffer_physical;
    if (rb_base >= fbphys && rb_base < fbphys + 0x10000000) {
        volatile uint32 *ring = (volatile uint32 *)((uint8 *)d->framebuffer + (rb_base - fbphys));
        uint32 n = 1ul << (((rb_cntl & 0x3f) < 2 ? 2 : (rb_cntl & 0x3f)) + 1);
        uint32 start = (rptr - 16) & (n - 1);
        printf("ring in VRAM at %p, words before the read pointer (as loaded):\n", ring);
        for (uint32 i = 0; i < 24; i++) {
            uint32 idx = (start + i) & (n - 1);
            printf("  [%04lx] %08lx%s\n", (unsigned long)idx, (unsigned long)ring[idx],
                   idx == (rptr & (n - 1)) ? "  <- rptr" : "");
        }
    } else {
        printf("ring not in the framebuffer aperture (system memory or GART)\n");
    }

    res->close(d);
    return 0;
}
