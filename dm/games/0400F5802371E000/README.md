# ELDEN RING Tarnished Edition (0400F5802371E000)

Experimental. The profile (game.tsv, patches.py, shader tables) and the renderer fixes come from
[0xm3trix/elden-native](https://github.com/0xm3trix/elden-native) v0.14, updated to v0.23 (MIT, based on Banana Native v0.3.54), merged into
VorteX Asterwake for ArmadaOS on the AYN Odin 3. Only update 1.0.1 (main `ae47a0f4…`) is supported, as a `.nup` of the
player's own game (about 44 GB). Upstream tested it on Android (REDMAGIC 11S Pro, 16 GB, Adreno 840); the Odin 3 is untested.

## What was merged

- `dm/games/0400F5802371E000/`: the profile as published (21,258 shaders in shader_map.tsv). `mem_reserve` is 9.75 GiB:
  a 12 GB Odin may not have the room; 16 GB is what upstream tested.
- `dm/gfx/tools/shader_split.py`: FromSoftware DCX (DFLT and KRAK), BND4 and CGSB readers. KRAK streams go through
  `liber_dcx.so` (`DM_ER_DCX_LIB`), built from `dm/third_party/ooz` (`er_dcx.cpp` + `kraken.cpp`) instead of upstream's Rust
  crate: `linux/tools/linux-pack.sh dcx` builds it, and the Odin AppImage carries one (`usr/lib/er_dcx`).
- `dm/gfx/vk_android/vka_tess.h` and the tessellation key's `tess_mode`: NVN2 execution modes from the programs' control
  sections, and the Guidance of Grace ribbon fix. Asterwake already had patch draws (patch size, domain origin); only the
  modes were added, and only for this game (`DM_ER_TESS_MODE`).
- Turnip fixes, all gated to this title ID: the trimmed six-colour Limgrave pass (`DM_ER_TRIM`), attachment matching by image
  serial (`DM_ER_RT_SERIAL`), 256-draw submission parts, 12 submission slots (`DM_VK_SUBMIT_DEPTH`), the cumulative
  samples-passed counter (`DM_ER_CUMULATIVE_OQ`) and the 60 Hz pacing adjustment (`DM_ER_PACING`).
- `dm/host/loader.c`: the launch-image options below.

## From elden-native 0.23 (merged 2026-12-17)

- Soft particle sprites (fog, smoke) drawn as whole quads instead of half triangles (`DM_ER_FOG_QUADS`, vka_tess.h, vka_draw.c).
- RGBA8_UINT images with UBWC created with their UNORM and sRGB views on Turnip with the Adreno 830, the Odin 3's GPU (`DM_ER_RGBA8_FMTLIST`, vka_tex.c), and
  one-cube NVN views read as six faces (vka_tex.c).
- Up to 24 submission slots (`DM_VK_SUBMIT_DEPTH`, default still 12 for this game), the pool trial `DM_ER_POOL_2032` (656 + 2032 MiB, launch only).
- ZeroFG 1.3.0 frame generation (`dm/third_party/zerofg`, `lsfg/zero.cpp`): Vulkan only, no Lossless.dll. On Linux it builds into the host and the game option
  *ZeroFG frame generation (2×)* turns it on (AppRun). The Snapdragon NPU backend (`lsfg_hex.c`, `lsfg/hexagon`, BacterIA) needs Android hardware buffers and
  FastRPC: on Linux `linux/host/lsfg_hex_linux.c` reports it unavailable and generation stays on the GPU.
- Kept ours where upstream differs: DM_ER_TIMING's `40` and `40only`, the fixed 50 % scene default and the DLSS stand-in's input share.

Not merged: upstream's Android launcher (Java UI, app ID, icons), its Rust decoder and a crash-log probe.

## Options (Options of the game, or `~/.config/asterwake/0400F5802371E000.env`)

| line | effect |
|---|---|
| `DM_ER_TIMING=60` | the 30 FPS mode (the one the game runs in here) and the 40 FPS mode use the 60 FPS frame time (experimental 60 FPS); `40`: both modes use the 40 FPS frame time, a steady 40 FPS (Odin 3: 40.0 in play); `40only` changes only the 40 FPS mode |
| `DM_ER_OUTPUT=720` or `900` | output framebuffer 1280×720 or 1600×900 instead of 1920×1080. Broken on this host: the DLSS network stays 1536×864 and the 3D picture is cut and enlarged; no launcher option |
| `DM_ER_SCENE=50` … `100` (game options for 62.5 to 100) | fixed dynamic resolution scale (50, 62.5, 75, 87.5, 100; default 50) of the 1920×1080 render targets. The game declares the DLSS network's one input size (768×432) whatever it renders, so the host's stand-in is told the real share (`DM_VK_DLSS_IN_PCT`, set to the same percentage): before 1.0.7 it took 768×432 of a 960×540 picture (3D enlarged by 1.25, character right of centre, smeared when the camera turns). `dynamic` keeps the game's own scale (shows the picture enlarged) |

Every `DM_ER_*` switch is in docs/env_switches.tsv.
