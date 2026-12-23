# amigaos4-radeon9200gl

A native **`mesa.library` (v1.2 ABI)** implementation for **AmigaOS 4.1 Final Edition** on systems with an **ATI Radeon 9200 (RV280 / R200)** graphics card (such as the PowerPC Mac mini G4).

## Screenshots (Mac mini G4, AmigaOS 4.1 FE Update 3, ATI Radeon 9200)

All five ArtCraft office applications running live via `amigaos4-radeon9200gl` (`Warp3D.library` V5 / `W3D_R200.library`):

### PdfCraft
![PdfCraft running on AmigaOS 4.1 FE with Radeon 9200](screenshots/pdfcraft.png)

### WordCraft
![WordCraft running on AmigaOS 4.1 FE with Radeon 9200](screenshots/wordcraft.png)

### GridCraft
![GridCraft running on AmigaOS 4.1 FE with Radeon 9200](screenshots/gridcraft.png)

### DeckCraft
![DeckCraft running on AmigaOS 4.1 FE with Radeon 9200](screenshots/deckcraft.png)

### DesignCraft
![DesignCraft running on AmigaOS 4.1 FE with Radeon 9200](screenshots/designcraft.png)

## Why this exists

The official AmigaOS 4 `mesa.library` port (Mesa 26.1.5 by kas1e) targets Gallium/RadeonSI (`RadeonHD_RM.resource` and `RadeonRX_RM.resource`) and does not support legacy R200 cards or include a software fallback.

Modern AmigaOS 4 ports — notably the Rust ArtCraft office suite (**DesignCraft, PdfCraft, DeckCraft, GridCraft, WordCraft**) — render their UI through **`egui` + `egui-wgpu` + `wgpu_hal::gles`**, which requires **OpenGL ES 3.0** (`mesa.library` v1.2+). Legacy OpenGL 1.3 drivers (`minigl.library`, Mesa Amber `r200_dri.so`) cannot satisfy `wgpu_hal::gles` directly because the Radeon 9200 lacks GLSL / ES 2.0–3.0 shader hardware.

However, the Craft suite rasterizes document pages on the CPU (`vello_cpu` / `tiny_skia`) and uses the GPU primarily for 2D textured, vertex-colored, scissored UI triangles (`egui-wgpu`) plus a fullscreen present blit (`wgpu`).

## Architecture

`amigaos4-radeon9200gl` implements a hybrid **GLES 3.0 + OpenGL 3.3 compatibility `mesa.library` v1.2**:

1. **Exact frozen `mesa.library` v1.2 ABI (`tools/gen_mesa_abi.py`):**
   - Auto-generated from `include/interfaces/mesa.xml` (`struct MesaIFace`, all 1,315 method slots verified with `_Static_assert`).
   - Fast binary-search `MesaGetProcAddress()` covering core GLES 3.0 / GL 3.3 plus OES/EXT/KHR/ARB aliases queried by `wgpu_hal::gles` (`glow`).
   - Built with `-nostartfiles -nostdlib` (zero CRT dependencies), so it works seamlessly with both **`clib4.library`** applications (Craft suite) and **`newlib.library`** applications.
2. **GLES 3.0 Object & Shader Reflection Frontend:**
   - Full VBO, IBO, UBO (`glBindBufferBase`/`Range`), PBO (`GL_PIXEL_UNPACK_BUFFER`), VAO (`glVertexAttribPointer`/`IPointer`), FBO, Renderbuffer, Sampler, and Texture (`glTexStorage2D`, NPOT textures, `glReadPixels`, `glBlitFramebuffer`) state tracking.
   - GLSL ES 3.00 declaration parser & pipeline classifier recognizing `egui-wgpu` (`vs_main` + `fs_main_gamma_framebuffer` / `fs_main_linear_framebuffer`), `wgpu` present pass (`gl_VertexID` + `present_texture` + `linear_to_srgb`), general 2D/3D shaders, and OpenGL 1.x fixed-function calls.
3. **Warp3D R200 Hardware Fast-Path (`src/r9200_w3d.c`):**
   - Uses AmigaOS 4.1 FE's built-in `Warp3D.library` V5 (`W3D_R200.library`) so it safely coexists with `ATIRadeon.chip` and Workbench compositing.
   - Allocates an offscreen VRAM `BitMap` per window drawable matching the screen's native depth, pads NPOT textures to power-of-two with edge clamping (up to R200's 2048×2048 hardware limit), batches `W3D_DrawElements` hardware draws, and presents via VRAM-to-VRAM `BltBitMapRastPort()`.
4. **Coherent CPU Rasterizer Fallback (`src/r9200_swrast.c`):**
   - Transparently handles offscreen FBO rendering, sRGB linear/gamma conversion passes (4096-entry LUT), oversized (>2048px) textures, non-ADD blend equations, and systems without Warp3D.
   - Integer fast path for the common case (no perspective, no depth test, no blending or egui's two blend modes, `CLAMP_TO_EDGE` textures, all colour channels written): colour and texture coordinates are stepped in 16.16 fixed point, so the G4 does no float-to-int conversion per pixel. Coverage is the same as the float path; colours can differ from it by a few steps in 255. About 5x faster on the G4: on the PowerBook5,7 at 833 MHz, `make bench` went from 2.04 s to 0.41 s for a frame of 4,000 glyphs and 60 panels at 1024x768.
5. **Chip detection (`src/r9200_chip.c`):**
   - Finds the ATI display chip on PCI at library init and names it in `GL_RENDERER` and `GL_VERSION`.

## Radeon 9500–9800 (R300 family)

AmigaOS 4.1 FE's Warp3D has hardware drivers for the R100 and the R200 family only. On an R300-family chip (Radeon 9500, 9600, 9700, 9800, the Mobility Radeon 9600/9700 in the 15" and 17" PowerBook G4) `W3D_R200.library` still reports 3D hardware, but every context fails (error -4). `mesa.library` recognises these chips, does not try Warp3D, and draws everything with the CPU rasterizer:

```
GL_RENDERER: ATI Mobility Radeon 9600/9700 (RV350/RV360 / Software)
GL_VERSION:  OpenGL ES 3.0 Mesa 26.1.5 (Mobility Radeon 9600/9700)
```

Tested on a PowerBook5,7 (17", Mobility Radeon 9700, 1002:4E50). On a Radeon 9200 (Mac mini G4) the Warp3D path is used as before.

## Building

### Cross-compiling for AmigaOS 4 (PowerPC)
```sh
make CC=/opt/amiga-ppc-16.2/bin/ppc-amigaos-gcc
```
Or build the complete `.lha` distribution archive:
```sh
make amigaos4-lha CC=/opt/amiga-ppc-16.2/bin/ppc-amigaos-gcc
```
This produces:
- `build/mesa.library` — copy to `LIBS:mesa.library` on AmigaOS 4.1 FE
- `build/r9200_gltest` — native Workbench GLES 3.0 smoke test
- `build/radeon9200gl.lha` — AmigaOS 4 release archive

### Running host unit tests (macOS / Linux)
```sh
make test
make bench    # CPU rasterizer: float path vs integer fast path, time and pixel difference
python3 tests/ci/test_os4depot_release.py
```

## Runtime Environment Variables

Set with `SetEnv` (or in `ENVARC:`):

| Variable | Effect |
|---|---|
| `MESA_R9200_DEBUG=1` | Print context, Warp3D, and shader classification logs to serial debug output and `T:mesa_r9200.log` |
| `MESA_R9200_SW=1` | Force pure CPU software rendering + `WritePixelArray` presentation (bypasses Warp3D) |
| `MESA_R9200_NO_SRGB=1` | Skip linear↔sRGB LUT conversion for extra speed (allows Warp3D direct present quad) |
| `MESA_R9200_NO_FAST=1` | Use only the float CPU rasterizer (turns the integer fast path off, to compare) |

## Installation on AmigaOS 4.1 FE (Mac mini G4, PowerBook G4)

1. Copy `Libs/mesa.library` from the release archive to `LIBS:mesa.library` (back up any existing file first).
2. Ensure `clib4.library` (v2.5+) is installed in `LIBS:` (required by the Craft suite).
3. Run `r9200_gltest` to verify `mesa.library` opens and renders cleanly.
4. Launch `PdfCraft`, `WordCraft`, `GridCraft`, `DeckCraft`, or `DesignCraft`.
