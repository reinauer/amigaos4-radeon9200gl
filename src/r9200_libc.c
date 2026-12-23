/* SPDX-License-Identifier: MIT */
#include "r9200_libc.h"
#include <stdarg.h>

#ifdef __amigaos4__
#include <exec/exec.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

extern struct ExecIFace *IExec;
extern struct DOSIFace *IDOS;
#else
#include <stdlib.h>
#include <stdio.h>
#endif

int r9200_debug_level = 0;
int r9200_force_sw = 0;
int r9200_no_fastpath = 0;
int r9200_no_srgb = 0;
int r9200_r300_enable = 1;   /* MESA_R9200_R300=0 turns the R300 backend off */

/* --------------------------------------------------------------------------
 * Memory allocation (Exec AllocVecTags on OS4, malloc/free on host)
 * -------------------------------------------------------------------------- */

void *r9200_alloc(size_t size)
{
    if (size == 0) size = 1;
#ifdef __amigaos4__
    return IExec->AllocVecTags((uint32)size,
                               AVT_Type, MEMF_SHARED,
                               AVT_Alignment, 16,
                               TAG_DONE);
#else
    return malloc(size);
#endif
}

void *r9200_calloc(size_t nmemb, size_t size)
{
    size_t total = nmemb * size;
    if (total == 0) total = 1;
#ifdef __amigaos4__
    return IExec->AllocVecTags((uint32)total,
                               AVT_Type, MEMF_SHARED,
                               AVT_Alignment, 16,
                               AVT_ClearWithValue, 0,
                               TAG_DONE);
#else
    return calloc(nmemb, size);
#endif
}

void *r9200_realloc(void *ptr, size_t old_size, size_t new_size)
{
    void *nptr;
    if (new_size == 0) {
        r9200_free(ptr);
        return NULL;
    }
    nptr = r9200_alloc(new_size);
    if (!nptr) return NULL;
    if (ptr && old_size > 0) {
        size_t cp = old_size < new_size ? old_size : new_size;
        r9200_memcpy(nptr, ptr, cp);
        r9200_free(ptr);
    }
    return nptr;
}

void r9200_free(void *ptr)
{
    if (!ptr) return;
#ifdef __amigaos4__
    IExec->FreeVec(ptr);
#else
    free(ptr);
#endif
}

/* --------------------------------------------------------------------------
 * Memory & string routines (word-aligned fast path for PPC)
 * -------------------------------------------------------------------------- */

void *r9200_memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if ((((uintptr_t)d | (uintptr_t)s) & 3u) == 0) {
        uint32_t *dw = (uint32_t *)d;
        const uint32_t *sw = (const uint32_t *)s;
        while (n >= 16) {
            dw[0] = sw[0];
            dw[1] = sw[1];
            dw[2] = sw[2];
            dw[3] = sw[3];
            dw += 4; sw += 4; n -= 16;
        }
        while (n >= 4) {
            *dw++ = *sw++;
            n -= 4;
        }
        d = (uint8_t *)dw;
        s = (const uint8_t *)sw;
    }
    while (n--) *d++ = *s++;
    return dst;
}

void *r9200_memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0) return dst;
    if (d < s) {
        return r9200_memcpy(dst, src, n);
    } else {
        d += n;
        s += n;
        while (n--) *--d = *--s;
        return dst;
    }
}

void *r9200_memset(void *dst, int c, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    if (n >= 16 && (((uintptr_t)d) & 3u) == 0) {
        uint32_t w = (uint32_t)v | ((uint32_t)v << 8) | ((uint32_t)v << 16) | ((uint32_t)v << 24);
        uint32_t *dw = (uint32_t *)d;
        while (n >= 16) {
            dw[0] = w; dw[1] = w; dw[2] = w; dw[3] = w;
            dw += 4; n -= 16;
        }
        while (n >= 4) {
            *dw++ = w;
            n -= 4;
        }
        d = (uint8_t *)dw;
    }
    while (n--) *d++ = v;
    return dst;
}

int r9200_memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb) return (int)*pa - (int)*pb;
        pa++; pb++;
    }
    return 0;
}

size_t r9200_strlen(const char *s)
{
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

int r9200_strcmp(const char *a, const char *b)
{
    while (*a && (*a == *b)) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int r9200_strncmp(const char *a, const char *b, size_t n)
{
    while (n && *a && (*a == *b)) { a++; b++; n--; }
    if (n == 0) return 0;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char *r9200_strstr(const char *haystack, const char *needle)
{
    size_t nlen;
    if (!haystack || !needle) return NULL;
    nlen = r9200_strlen(needle);
    if (nlen == 0) return (char *)haystack;
    for (; *haystack; haystack++) {
        if (*haystack == *needle && r9200_strncmp(haystack, needle, nlen) == 0)
            return (char *)haystack;
    }
    return NULL;
}

char *r9200_strncpy(char *dst, const char *src, size_t n)
{
    size_t i = 0;
    if (n == 0) return dst;
    while (i + 1 < n && src && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    return dst;
}

char *r9200_strdup(const char *s)
{
    size_t len;
    char *copy;
    if (!s) return NULL;
    len = r9200_strlen(s);
    copy = (char *)r9200_alloc(len + 1);
    if (!copy) return NULL;
    r9200_memcpy(copy, s, len + 1);
    return copy;
}

#ifdef __amigaos4__
/* Provide freestanding GCC builtins when linking -nostdlib */
void *memcpy(void *d, const void *s, size_t n) { return r9200_memcpy(d, s, n); }
void *memmove(void *d, const void *s, size_t n) { return r9200_memmove(d, s, n); }
void *memset(void *d, int c, size_t n) { return r9200_memset(d, c, n); }
int   memcmp(const void *a, const void *b, size_t n) { return r9200_memcmp(a, b, n); }
#endif

/* --------------------------------------------------------------------------
 * Compact IEEE-754 single-precision math
 * -------------------------------------------------------------------------- */

typedef union { float f; uint32_t u; } f32_u;





float r9200_sqrtf(float x)
{
    f32_u v;
    float g;
    if (x <= 0.0f) return 0.0f;
    v.f = x;
    v.u = 0x1FBD1DF5u + (v.u >> 1);
    g = v.f;
    g = 0.5f * (g + x / g);
    g = 0.5f * (g + x / g);
    g = 0.5f * (g + x / g);
    return g;
}

static float wrap_pi(float x)
{
    const float TWO_PI = 6.2831853071795864769f;
    const float PI     = 3.14159265358979323846f;
    float k = r9200_floorf((x + PI) / TWO_PI);
    return x - k * TWO_PI;
}

float r9200_sinf(float x)
{
    const float PI = 3.14159265358979323846f;
    float y, y2;
    x = wrap_pi(x);
    if (x > PI * 0.5f) x = PI - x;
    else if (x < -PI * 0.5f) x = -PI - x;
    y = x;
    y2 = y * y;
    /* Minimax polynomial on [-pi/2, pi/2] */
    return y * (1.0f + y2 * (-0.16666667f + y2 * (0.0083333310f + y2 * (-0.00019840874f + y2 * 2.7525562e-6f))));
}

float r9200_cosf(float x)
{
    return r9200_sinf(x + 1.57079632679489661923f);
}

float r9200_tanf(float x)
{
    float c = r9200_cosf(x);
    if (r9200_fabsf(c) < 1e-7f) return (c >= 0.0f) ? 1e7f : -1e7f;
    return r9200_sinf(x) / c;
}

float r9200_log2f(float x)
{
    f32_u v;
    int32_t e;
    float m, y, y2;
    if (x <= 0.0f) return -1e30f;
    v.f = x;
    e = (int32_t)((v.u >> 23) & 0xFFu) - 127;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;
    m = v.f;
    /* Reduce m to [sqrt(0.5), sqrt(2)] */
    if (m > 1.41421356f) {
        m *= 0.5f;
        e += 1;
    }
    y = (m - 1.0f) / (m + 1.0f);
    y2 = y * y;
    /* ln(m) = 2 * y * (1 + y^2/3 + y^4/5 + y^6/7 + y^8/9) */
    {
        float lnm = 2.0f * y * (1.0f + y2 * (0.33333333f + y2 * (0.20000000f + y2 * (0.14285714f + y2 * 0.11111111f))));
        return (float)e + lnm * 1.4426950408889634f;
    }
}

float r9200_exp2f(float x)
{
    int32_t ei;
    float f, p;
    f32_u v;
    if (x < -126.0f) return 0.0f;
    if (x > 127.0f)  return 3.4e38f;
    ei = (int32_t)r9200_floorf(x);
    f = x - (float)ei;
    /* 2^f on [0, 1] */
    p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * 0.00133336f))));
    v.u = (uint32_t)(ei + 127) << 23;
    return v.f * p;
}

float r9200_powf(float base, float exp)
{
    if (exp == 0.0f) return 1.0f;
    if (base <= 0.0f) return 0.0f;
    return r9200_exp2f(exp * r9200_log2f(base));
}

/* --------------------------------------------------------------------------
 * Fast sRGB <-> linear LUTs
 * -------------------------------------------------------------------------- */

uint8_t r9200_lin12_to_srgb8[4096];
uint8_t r9200_srgb8_to_lin8[256];
float   r9200_srgb8_to_linf[256];
static int     s_srgb_ready = 0;

void r9200_srgb_init(void)
{
    int i;
    if (s_srgb_ready) return;
    for (i = 0; i < 4096; i++) {
        float c = (float)i / 4095.0f;
        float s;
        if (c <= 0.0031308f) s = 12.92f * c;
        else s = 1.055f * r9200_powf(c, 1.0f / 2.4f) - 0.055f;
        int iv = (int)(r9200_clampf(s, 0.0f, 1.0f) * 255.0f + 0.5f);
        r9200_lin12_to_srgb8[i] = (uint8_t)iv;
    }
    for (i = 0; i < 256; i++) {
        float s = (float)i / 255.0f;
        float c;
        if (s <= 0.04045f) c = s / 12.92f;
        else c = r9200_powf((s + 0.055f) / 1.055f, 2.4f);
        r9200_srgb8_to_linf[i] = r9200_clampf(c, 0.0f, 1.0f);
        r9200_srgb8_to_lin8[i] = (uint8_t)(r9200_srgb8_to_linf[i] * 255.0f + 0.5f);
    }
    s_srgb_ready = 1;
}




/* --------------------------------------------------------------------------
 * Diagnostics & Environment
 * -------------------------------------------------------------------------- */

void r9200_env_init(void)
{
#ifdef __amigaos4__
    char buf[32];
    if (IDOS) {
        if (IDOS->GetVar("MESA_R9200_DEBUG", buf, sizeof(buf), 0) > 0) {
            r9200_debug_level = (buf[0] >= '0' && buf[0] <= '9') ? (buf[0] - '0') : 1;
        }
        if (IDOS->GetVar("MESA_R9200_SW", buf, sizeof(buf), 0) > 0) {
            r9200_force_sw = (buf[0] != '0');
        }
        if (IDOS->GetVar("MESA_R9200_NO_FAST", buf, sizeof(buf), 0) > 0) {
            r9200_no_fastpath = (buf[0] != '0');
        }
        if (IDOS->GetVar("MESA_R9200_NO_SRGB", buf, sizeof(buf), 0) > 0) {
            r9200_no_srgb = (buf[0] != '0');
        }
        if (IDOS->GetVar("MESA_R9200_R300", buf, sizeof(buf), 0) > 0) {
            r9200_r300_enable = (buf[0] != '0');
        }
    }
#else
    const char *e;
    e = getenv("MESA_R9200_DEBUG");
    if (e && *e) r9200_debug_level = atoi(e);
    e = getenv("MESA_R9200_SW");
    if (e && *e) r9200_force_sw = atoi(e);
    e = getenv("MESA_R9200_NO_FAST");
    if (e && *e) r9200_no_fastpath = atoi(e);
    e = getenv("MESA_R9200_NO_SRGB");
    if (e && *e) r9200_no_srgb = atoi(e);
    e = getenv("MESA_R9200_R300");
    if (e && *e) r9200_r300_enable = atoi(e);
#endif
}

void r9200_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
#ifdef __amigaos4__
    if (IExec) {
        uint32 a1 = va_arg(ap, uint32);
        uint32 a2 = va_arg(ap, uint32);
        uint32 a3 = va_arg(ap, uint32);
        uint32 a4 = va_arg(ap, uint32);
        uint32 a5 = va_arg(ap, uint32);
        uint32 a6 = va_arg(ap, uint32);
        IExec->DebugPrintF("[mesa.r9200] ");
        IExec->DebugPrintF(fmt, a1, a2, a3, a4, a5, a6);
        IExec->DebugPrintF("\n");
        if (IDOS && r9200_debug_level >= 1) {
            BPTR fh = IDOS->Open("T:mesa_r9200.log", MODE_READWRITE);
            if (fh) {
                IDOS->ChangeFilePosition(fh, 0, OFFSET_END);
                IDOS->FPrintf(fh, "[mesa.r9200] ");
                IDOS->FPrintf(fh, fmt, a1, a2, a3, a4, a5, a6);
                IDOS->FPrintf(fh, "\n");
                IDOS->Close(fh);
            }
        }
    }
#else
    fprintf(stderr, "[mesa.r9200] ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
#endif
    va_end(ap);
}
