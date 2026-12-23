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
#include <proto/exec.h>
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
