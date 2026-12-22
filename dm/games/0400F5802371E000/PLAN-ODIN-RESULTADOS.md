# PLAN-ODIN: results

Plan: [PLAN-ODIN.md](PLAN-ODIN.md). Done on the AYN Odin 3 (ArmadaOS) 2026-12-20 to 2026-12-22, branch `elden-ring`. No release was published.

## Summary

- **1. Profiles on demand: done** (fd0b285a). Prepare downloads the pack tools (17.8 MB) and the one profile it needs instead of the whole source (138 MB); a
  *Game profiles* page in the GTK launcher lists, downloads and deletes profiles, Switch 1 profiles behind a switch. Needs the release assets
  (`linux/tools/release-assets.sh`) uploaded with the next release; without them Prepare falls back to the full source archive as before.
- **2. Banana Native 0.4.0 Preview: three ports and one Linux feature.** Mario Kart World 1.9.0, the Ocarina of Time 1.1.1 label, the 900p resolution step,
  and a save backup before update and Prepare. The rest dropped with reasons below (most conflict with this fork, 1,147 commits apart, or are Android-only).
- **3. PR #14: done** ([PR14-RESULTADOS.md](PR14-RESULTADOS.md)). True 720p +4 %, 24 submission slots +5 % on top, the tessellation fix free; 48.4 → 52.7 FPS
  at 60 uncapped. Paired / non-precise occlusion queries no gain.
- **4. Vela FrameGen HUD-less mark: written** (7ec5b665, `DM_VK_VELAFG_HUDLESS`, off by default); measurements below.

## 1. Game profiles on demand

| | download | unpacked on the SD/home |
|---|---|---|
| before (whole source archive) | 138 MB | 549 MB |
| now, release assets present | 17.8 MB tools + 0.5 MB Elden Ring profile (2.1 MB OoT) | 72 MB + 5 MB |
| now, no release assets (fallback) | 138 MB | 207 MB (no Switch 1 profiles kept) |

- Same pack: a Prepare of the Elden Ring dump with the tools and the downloaded profile (`DM_GAMES_DIR`) wrote `main` and `sdk` byte-identical to the pack made
  before; only `game.tsv`'s build line, `build_src` and the logs differ (newer commit). The test pack was deleted.
- The profile list (156 profiles, 21 Switch 2) downloads and deletes from a test release; the page was driven with the pad (screenshots).
- Switch 1 dumps (the Peanuts `.nup` files on the SD) now show "A Switch 1 game: Asterwake runs Switch 2 games. For Switch 1, Peanuts Native is recommended"
  instead of a missing host.
- Not tested: Prepare of Ocarina of Time from scratch (the dump is no longer on the console).

## 2. Banana Native 0.4.0 Preview

| item | Banana Native | here | why |
|---|---|---|---|
| Qualcomm host-memory arena (OOM) | 1343d316 | dropped | ArmadaOS has `vm.max_map_count` 2147483642 and Turnip, not the Qualcomm driver the fix is for |
| Save store lock | 2750b2c2 | dropped | AppRun already holds a per-game `flock` for the whole run; the port needs NACP code this fork lacks |
| Save backup before update / Prepare | (0.4.0 feature) | 6ec144c3 | `AppRun --backup-saves`: copy to `save-backups/<ID>/<time>-before-<why>`, skipped when unchanged or the game runs; tested on a copy |
| Pipeline cache save skip | 416b5e15 | dropped | this fork already skips a cache that did not grow (`g_pc_size`) and saves during the boot hold; the hash stamp conflicted with our newer saver |
| Mario Kart World 1.9.0 | 2b9cc804 | 602f61f8 | conflicts resolved by hand; the Linux host builds; not played (no 1.9.0 dump here) |
| Ocarina of Time 1.1.1 label | fe81d722 | 4b545faf | display version only, same build |
| Phone 900p | 0559314a | 80ebbe10 | as the Linux launcher's *Game resolution* (`DM_WINDOW_SIZE`) for games sized by `window_fn` / `res_levels` / `render_cfg`; not measured |
| LZ4B NUP extents | b65cc357, 1a99de67 | not ported | conflicts in `hle_fs.c` / `nup_image.h`; no LZ4B `.nup` here to test |
| Shader scan skip (Kirby, Fast Fusion, Welcome Tour) | 6f3213b2 | not ported | conflicts in `shader_split.py`; none of those dumps here |
| Thermal-aware Prepare queue | 340c94bb | not ported | Android `PackService` only |
| Inline keyboard prefill | a27884a8, cdd06e4f | not ported | conflicts in `hle_swkbd.c`; the Linux on-screen keyboard is our own |
| LDN IDs from control.nacp | 59edb6e5 | not ported | no local wireless on the Linux host |
| Horizon error codes | 1631b1f3 | not ported | Android only |
| Xenoblade X profile | cc1296ca … | not ported | Android build integration (gradle, Java) plus profile; no dump here |
| Hyrule Warriors status | b12e73a9 | not ported | README status rows only |
| Native FG (read) | 70891bf9 | read, not ported | needs per-game UI keys (`fg_ui_pre`, `fg_ui_layer`) and costs about 4.6 ms a generated frame on an Adreno 830; Elden Ring has no keys there. Vela's FG is the Odin path |

## 3. PR #14

See [PR14-RESULTADOS.md](PR14-RESULTADOS.md): 720p (B) 48.4 → 50.3 FPS, 24 slots 52.7, paired OQ / non-precise queries no gain, tessellation fix kept (all 11
patch-draw keys get their real mode). The old `DM_ER_OUTPUT=720` framebuffer write had to go: with it the 3D was cut and enlarged.

## 4. Vela FrameGen: HUD-less image

Vela FrameGen 2x with the game's motion (GSR2), 720p, 24 slots, tessellation fix, game capped at 40 (`DM_ER_TIMING=40`), same save and script as section 3.

| id | HUD-less | runs | game FPS | 1 % low | shown FPS (Vela's log, end of run) | notes |
|---|---|---|---|---|---|---|
| V0 | no | 1 valid | 39.8 | 22.8 | 75.0 | the other V0 run got no motion marks (Vela fell back to its own optical flow, `gm=0`): left out |
| V1 | yes | 2 | 39.4 | 21.3 | 74.2-74.8 | `HUDless capture active! 1280x720 fmt=64`; game motion active |
| V2 | — | 0 | | | | not run: the 4.2 checks were not done |

- **First try (V1, the DLSS output):** Vela's layer copies the image (`HUDless capture active! 1280x720`), but its matte needs the swapchain's size, so it never
  engaged.
- **Second try (V1b, 2026-12-22): the 1920x1080 picture before the interface.** `DM_VK_PASSLOG` showed Elden Ring's frame end: DLSS op, the game's post passes on
  its A2B10G10R10 target, then a pass on a 1920x1080 RGBA8 target that opens with a full-screen draw (pixel shader `985125954dcd8a70`, the scene scaled to
  1080p) and continues with the HUD; text atlases (416x64) and a second HUD pass follow. With `DM_VK_VELAFG_HUDLESS=1` the pass now ends after that draw and the
  mark names its target: Vela logs `HUDless capture active! 1920x1080 fmt=37`. Picture unchanged by the split; game FPS 39.4-39.7, shown FPS 74.1 (as V0).
- **But Vela does not use the matte with the game's motion:** its layer turns the HUD-less matte off whenever game motion vectors are present (`!hasGm` in the
  matte condition) and uses its plain HUD-less extraction instead, which logs nothing. Whether that extraction now protects the HUD could not be told from logs
  or screenshots (`VELA_NPUFG_HUD_DEBUG=1` showed no tint in three shots, which may be real frames). Needs a look on the console during fast camera turns.
  `DM_VK_VELAFG_HUDLESS` stays off by default.
- 4.2 (reversed depth, jitter, resets) not checked yet; the marks still say depth reversed (`flags 0x91`), no jitter. At 720p the render size Vela gets is
  960x540 of 1920x1080 targets, as before.

## Setup

Host built from this branch over armada-1.0.13's AppImage, Turnip from Mesa 26.3.1 (`mesa-vulkan-drivers-26.3.1-1.fc44.armada`), Adreno 830, GPU at 1100 MHz,
each run started under 42 °C. Vela's layer from its Decky plugin (source 980d1a5).
