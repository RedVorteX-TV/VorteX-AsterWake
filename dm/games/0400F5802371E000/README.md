# ELDEN RING Tarnished Edition (0400F5802371E000)

Experimental. The profile (game.tsv, patches.py, shader tables) and the renderer fixes come from
[0xm3trix/elden-native](https://github.com/0xm3trix/elden-native) v0.14, updated to v0.23 (MIT, based on Banana Native v0.3.54), merged into
VorteX Asterwake for ArmadaOS on the AYN Odin 3. Only update 1.0.1 (main `ae47a0f4…`) is supported, as a `.nup` of the
player's own game (about 44 GB). Upstream tested it on Android (REDMAGIC 11S Pro, 16 GB, Adreno 840); on the Odin 3 it plays (release armada-1.0.13, measurements below).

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
  serial (`DM_ER_RT_SERIAL`), 256-draw submission parts, 24 submission slots (`DM_VK_SUBMIT_DEPTH`; 12 before 2026-12-22), the cumulative
  samples-passed counter (`DM_ER_CUMULATIVE_OQ`) and the 60 Hz pacing adjustment (`DM_ER_PACING`).
- `dm/host/loader.c`: the launch-image options below.

## From elden-native 0.23 (merged 2026-12-17)

- Soft particle sprites (fog, smoke) drawn as whole quads instead of half triangles (`DM_ER_FOG_QUADS`, vka_tess.h, vka_draw.c).
- RGBA8_UINT images with UBWC created with their UNORM and sRGB views on Turnip with the Adreno 830, the Odin 3's GPU (`DM_ER_RGBA8_FMTLIST`, vka_tex.c), and
  one-cube NVN views read as six faces (vka_tex.c).
- 24 submission slots by default (`DM_VK_SUBMIT_DEPTH`, measured in PR14-RESULTADOS.md), the pool trial `DM_ER_POOL_2032` (656 + 2032 MiB, launch only).
- ZeroFG 1.3.0 frame generation (`dm/third_party/zerofg`, `lsfg/zero.cpp`): Vulkan only, no Lossless.dll. On Linux it builds into the host and the game option
  *ZeroFG frame generation (2×)* turns it on (AppRun). The Snapdragon NPU backend (`lsfg_hex.c`, `lsfg/hexagon`, BacterIA) needs Android hardware buffers and
  FastRPC: on Linux `linux/host/lsfg_hex_linux.c` reports it unavailable and generation stays on the GPU.
- Kept ours where upstream differs: DM_ER_TIMING's `40` and `40only`, the fixed 50 % scene default and the DLSS stand-in's input share.

Not merged: upstream's Android launcher (Java UI, app ID, icons), its Rust decoder and a crash-log probe.

## Vela FrameGen with the game's motion vectors (Linux, 2026-12-18; plan in VELA.md, phase 1)

- Game option *Vela FrameGen (NPU) with the game's motion vectors* = `NX_VELA_FG=1` (AppRun): loads Vela's implicit layer `VK_LAYER_VELA_npufg`
  (`VELA_NPUFG=1`, `VELA_NPUFG_GAMEMV=1`, `VELA_FG_MULT` = `NX_FRAMEGEN_MULT` or 2), adds its manifest folder to `VK_ADD_IMPLICIT_LAYER_PATH` (the host runs with
  HOME in the game's folder, where the loader never finds `~/.local/share/vulkan`), picks AMD's fused network `mlfi_fused_320_w8a8` (Vela's default RIFE network
  ignores game motion) and turns LSFG / ZeroFG off. Layer log: `~/.local/share/asterwake/0400F5802371E000/logs/vela-fg.log`.
- `vka_dlss.c` `vela_fg_mark_emit`: every DLSS evaluation writes the 256-byte `VELAFGM1` mark (Vela's published ABI 1, our own struct) with the DLSS motion
  (R16G16_SFLOAT) and depth (D24_UNORM_S8_UINT) images, render rectangle (960x540 at 50 %), GSR2's motion scale (raw -> UV delta), reversed depth (NVN's DLSS flags 0x4a
  say so too) and the reset flag. Switches `DM_VK_VELAFG`, `_DINV`, `_JMV`, `_MV` (docs/env_switches.tsv).
- Tested on the Odin 3 with Vela 0.28.0 (Decky plugin + NPU package), scripted runs on a copy of the save, camera turns both ways: the layer logs
  `VELAFGM1 GameMV+Depth active!`, in play every generated frame uses the game's vectors (`gm` 240 of 240 per interval), and Vela's dead-motion detector never
  fired; with the sign flipped (`DM_VK_VELAFG_MV=-1`, negative control) it fired 6 times. Game frame rate unchanged (40 cap: 38-40), about 80 shown.
  Not yet judged by eye in Game Mode.

## Vela's FSR 4 as the upscaler (Linux, 2026-12-18; VELA.md phase 2)

- Game options *Upscaler: FSR 4 (Vela, NPU)* / *FSR 4 Fast (Vela)* = `NX_VELA_SR=fsr4` / `fsr4fast` (AppRun): `DM_VK_DLSS` 5 (FSR 4.1.1) / 6 (FSR 4.1.2 Lite),
  `DM_VK_FSR4_DEV=1` (vka_dev.c enables mutable descriptor types, descriptor buffers and compute derivatives, nothing else changes), `VELA_NPU=1` with Vela's
  `VK_LAYER_VELA_npu` folder in `VK_ADD_IMPLICIT_LAYER_PATH`, the provider `usr/lib/vela/libawvela.so` and AMD's weights `usr/share/fsr4vk`.
- The provider: `linux/tools/fetch-vela-provider.sh` (Vela 980d1a5, 0.30.0: provider/fsr4vk + overlay, as Vela's aarch64 bench builds it; not committed,
  the AppImage build fetches it), `linux/host/vela/build-awvela.sh` -> libawvela.so (GPL-3.0; AMD's weights MIT; licences in usr/share/licenses/vela).
  The host side is `linux/host/vka_vela_fsr4.cpp` (dlopen, FFX API, from the Bloodborne port's integration on the same device).
- `vka_dlss.c` modes 5/6: `vela_in.comp` copies the colour rectangle (RGBA16F) and the depth (R32F), the motion (RG16F) is copied as it is, motion scale = NVN's
  scale x `DM_VK_GSR2_MV`, external exposure 1.0, LDR colour (the DLSS colour is A2B10G10R10 UNORM; `DM_VK_VELA_HDR`). FSR 4 draws 1920x1080 (the size of Vela's
  NPU graphs and of FSR 4.1.2 Lite), the scaling copy brings it to the DLSS output (1536x864) with the input's alpha. Any failure: GSR2 for that evaluation.
  The provider records into the command buffer itself, so the encoder thread is drained first (`vka_enc_sync`). With Vela FrameGen on, the provider writes the
  VELAFGM1 marks (ours would double them: FrameGen lost the game's vectors and the game fell to 20 FPS).
- Tested on the Odin 3 (Vela 0.28.0 installed, NPU package; scripted runs, 50 % scene, 40 FPS cap): FSR 4.1.1 on the NPU, HTP 4.1 ms, 0 fallbacks in 1200
  frames, 37.6-40 game FPS (GSR2: 39.5-40), picture clearly sharper than GSR2 (grass, leaves), colours right. FSR 4 Fast: the installed 0.28 daemon does not
  take the Lite network ("fallback nodaemon"), it runs on the GPU at 39.5-40 FPS. With Vela FrameGen: FSR 4 32.7-40 / FSR 4 Fast 31.9-40 game FPS, about
  70 shown, every generated frame in play on the game's vectors, no dead-motion fallback. Not yet judged by eye in Game Mode.

## Options (Options of the game, or `~/.config/asterwake/0400F5802371E000.env`)

| line | effect |
|---|---|
| `DM_ER_TIMING=60` | the 30 FPS mode (the one the game runs in here) and the 40 FPS mode use the 60 FPS frame time (experimental 60 FPS); `40`: both modes use the 40 FPS frame time, a steady 40 FPS (Odin 3: 40.0 in play); `40only` changes only the 40 FPS mode |
| `DM_ER_OUTPUT=720` | the scene and the DLSS output at 1280×720 instead of 1536×864 in handheld mode (from PR #14: two `MOVZ` of the render height and the step table's 720 skip); the framebuffer stays 1920×1080. Launcher option *720p output*. `900` is still the old framebuffer change and still cuts the picture |
| `DM_ER_SCENE=50` … `100` (game options for 62.5 to 100) | fixed dynamic resolution scale (50, 62.5, 75, 87.5, 100; default 50) of the 1920×1080 render targets. The game declares the DLSS network's one input size (768×432) whatever it renders, so the host's stand-in is told the real share (`DM_VK_DLSS_IN_PCT`, set to the same percentage): before 1.0.7 it took 768×432 of a 960×540 picture (3D enlarged by 1.25, character right of centre, smeared when the camera turns). `dynamic` keeps the game's own scale (shows the picture enlarged) |

Every `DM_ER_*` switch is in docs/env_switches.tsv.
