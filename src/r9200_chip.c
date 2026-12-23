/* SPDX-License-Identifier: MIT */
/*
 * Which ATI Radeon is in the machine.
 *
 * AmigaOS 4.1 FE's Warp3D has hardware drivers for the R100 (W3D_Radeon) and
 * the R200 family (W3D_R200: Radeon 8500 to 9250, Mobility 9000/9200), none
 * for the R300 family (Radeon 9500 to 9800, Mobility 9600/9700). On an R300
 * Warp3D is not tried at all and everything is drawn by the CPU path.
 *
 * Names and device IDs are from the public PCI ID database (pci-ids.ucw.cz).
 */
#include "r9200_internal.h"
#include "r9200_libc.h"

#ifdef __amigaos4__
#include <exec/exec.h>
#include <expansion/pci.h>
#include <proto/exec.h>
#include <proto/expansion.h>
extern struct ExecIFace *IExec;
#endif

static const R9200ChipInfo s_chips[] = {
    /* R200 family: W3D_R200.library */
    { 0x514C, R9200_FAMILY_R200, "ATI Radeon 8500",             "R200"   },
    { 0x514D, R9200_FAMILY_R200, "ATI Radeon 9100",             "R200"   },
    { 0x4966, R9200_FAMILY_R200, "ATI Radeon 9000",             "RV250"  },
    { 0x4C66, R9200_FAMILY_R200, "ATI Mobility Radeon 9000",    "RV250"  },
    { 0x5960, R9200_FAMILY_R200, "ATI Radeon 9250",             "RV280"  },
    { 0x5961, R9200_FAMILY_R200, "ATI Radeon 9200",             "RV280"  },
    { 0x5962, R9200_FAMILY_R200, "ATI Radeon 9200",             "RV280"  },
    { 0x5964, R9200_FAMILY_R200, "ATI Radeon 9200 SE",          "RV280"  },
    { 0x5C61, R9200_FAMILY_R200, "ATI Mobility Radeon 9200",    "RV280"  },
    { 0x5C63, R9200_FAMILY_R200, "ATI Mobility Radeon 9200",    "RV280"  },
    /* R300 family: no Warp3D driver */
    { 0x4144, R9200_FAMILY_R300, "ATI Radeon 9500",             "R300"   },
    { 0x4146, R9200_FAMILY_R300, "ATI Radeon 9700 PRO",         "R300"   },
    { 0x4E44, R9200_FAMILY_R300, "ATI Radeon 9700",             "R300"   },
    { 0x4E45, R9200_FAMILY_R300, "ATI Radeon 9500 PRO/9700",    "R300"   },
    { 0x4E46, R9200_FAMILY_R300, "ATI Radeon 9600 TX",          "R300"   },
    { 0x4148, R9200_FAMILY_R300, "ATI Radeon 9800",             "R350"   },
    { 0x4E48, R9200_FAMILY_R300, "ATI Radeon 9800",             "R350"   },
    { 0x4E49, R9200_FAMILY_R300, "ATI Radeon 9800",             "R350"   },
    { 0x4E4A, R9200_FAMILY_R300, "ATI Radeon 9800 XT",          "R360"   },
    { 0x4150, R9200_FAMILY_R300, "ATI Radeon 9600",             "RV350"  },
    { 0x4151, R9200_FAMILY_R300, "ATI Radeon 9600",             "RV350"  },
    { 0x4152, R9200_FAMILY_R300, "ATI Radeon 9600",             "RV360"  },
    { 0x4153, R9200_FAMILY_R300, "ATI Radeon 9550",             "RV350"  },
    { 0x4155, R9200_FAMILY_R300, "ATI Radeon 9600",             "RV350"  },
    { 0x4E51, R9200_FAMILY_R300, "ATI Radeon 9600",             "RV350"  },
    { 0x4E50, R9200_FAMILY_R300, "ATI Mobility Radeon 9600/9700", "RV350/RV360" },
    { 0x4E52, R9200_FAMILY_R300, "ATI Mobility Radeon 9500/9700 SE", "RV350" },
    { 0x4E56, R9200_FAMILY_R300, "ATI Mobility Radeon 9550",    "RV360"  },
};

static const R9200ChipInfo s_unknown = { 0, R9200_FAMILY_NONE, "Software Rasterizer", "CPU" };
static R9200ChipInfo s_other;
static char s_other_name[40];

const R9200ChipInfo *r9200_chip = &s_unknown;

const R9200ChipInfo *r9200_chip_lookup(uint16_t devid)
{
    for (size_t i = 0; i < sizeof(s_chips) / sizeof(s_chips[0]); i++)
        if (s_chips[i].devid == devid)
            return &s_chips[i];
    return NULL;
}

static void hex4(char *out, unsigned v)
{
    static const char hx[] = "0123456789abcdef";
    for (int i = 3; i >= 0; i--) { out[i] = hx[v & 15]; v >>= 4; }
}

void r9200_chip_set(uint16_t devid)
{
    const R9200ChipInfo *c;
    if (!devid) { r9200_chip = &s_unknown; return; }
    c = r9200_chip_lookup(devid);
    if (c) { r9200_chip = c; return; }
    /* An ATI chip not in the table: name it by its ID, leave Warp3D to decide */
    r9200_strncpy(s_other_name, "ATI Radeon (1002:xxxx)", sizeof(s_other_name));
    hex4(s_other_name + 17, devid);
    s_other.devid = devid;
    s_other.family = R9200_FAMILY_OTHER;
    s_other.name = s_other_name;
    s_other.codename = "unknown";
    r9200_chip = &s_other;
}

void r9200_chip_detect(void)
{
#ifdef __amigaos4__
    struct Library *eb = IExec->OpenLibrary("expansion.library", 50);
    struct PCIIFace *ipci = eb ? (struct PCIIFace *)IExec->GetInterface(eb, "pci", 1, NULL) : NULL;
    uint16_t found = 0;

    if (ipci) {
        for (int i = 0; i < 8 && !found; i++) {
            struct PCIDevice *d = ipci->FindDeviceTags(FDT_VendorID, 0x1002,
                                                       FDT_Index, i,
                                                       TAG_DONE);
            if (!d)
                break;
            /* the display controller, not its secondary function */
            if (d->ReadConfigByte(PCI_CLASS_DEVICE + 1) == 0x03)
                found = d->ReadConfigWord(PCI_DEVICE_ID);
            ipci->FreeDevice(d);
        }
        IExec->DropInterface((struct Interface *)ipci);
    }
    if (eb)
        IExec->CloseLibrary(eb);
    r9200_chip_set(found);
#endif
    R9200_LOG(1, "GPU: %s (%s, 1002:%04lx)", r9200_chip->name, r9200_chip->codename,
              (unsigned long)r9200_chip->devid);
}
