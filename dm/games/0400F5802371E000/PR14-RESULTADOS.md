# PR #14 on the Odin 3: results

Plan: [PR14.md](PR14.md) (section 3 of [PLAN-ODIN.md](PLAN-ODIN.md)). Measured 2026-12-20 to 2026-12-22 on the AYN Odin 3 (ArmadaOS), branch `elden-ring`.

## Summary

- **720p (B) against today (A): +1.9 FPS (+4 %)** at 60 FPS uncapped, and fewer slow frames (83 % → 76 % of frames over 16.7 ms, 1 % low 21.9 → 25.8). Small,
  because the 3D scene is still drawn at 960x540: Elden Ring's scene scale is a share of its 1920x1080 targets, not of the output, so only the work after the
  upscaler gets cheaper.
- **24 submission slots is the change that pays: +2.4 FPS on top of 720p** (B 50.3 → 52.7, slow frames 76 % → 59 %). Now the default for this game.
- Paired occlusion queries and queries without the precise bit: **no gain** (50.3 and 49.8 against 50.3). Left off.
- The tessellation fix costs nothing (E 52.4 against D 51.3, within the spread) and every patch-draw key now gets the program's real tessellation mode. Kept on.
- Kept as default: 720p as a launcher option (*720p output*), 24 slots, the tessellation fix. Overall **48.4 → 52.4-52.7 FPS (+8-9 %)** with 720p.

## A-E and isolated measurements

| config | runs | FPS (mean ± sd) | 1 % low | 0.1 % low | p50 ms | p95 ms | p99 ms | worst ms | > 16.7 ms | max CPU °C | max GPU °C | USB W |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| A: today (DLSS 1536x864, scene 50 %) | 3 | 48.4 ± 0.2 | 21.9 | 10.1 | 19.6 | 30.6 | 35.7 | 329 | 83 % | 73 | 76 | 10.6 (2 runs) |
| B: 720p (DLSS 1280x720, scene 50 %) | 3 | 50.3 ± 0.7 | 25.8 | 19.3 | 18.7 | 29.2 | 35.0 | 86 | 76 % | 73 | 76 | 10.5 (2 runs) |
| C: 720p, scene 62.5 % (1200x676) | 3 | 44.4 ± 0.7 | 22.1 | 15.2 | 21.5 | 34.1 | 40.0 | 130 | 92 % | 74 | 78 | 11.0 (2 runs) |
| D: B + 24 slots + paired OQ | 3 | 51.3 ± 1.0 | 25.8 | 20.9 | 17.4 | 30.1 | 35.8 | 64 | 67 % | 75 | 79 | 10.9 (2 runs) |
| E: D + tessellation fix | 3 | 52.4 ± 0.4 | 23.9 | 15.1 | 16.8 | 29.1 | 35.9 | 127 | 61 % | 70 | 73 | 10.5 (1 runs) |
| B + 24 slots only | 3 | 52.7 ± 0.8 | 25.9 | 19.1 | 16.8 | 29.2 | 34.6 | 59 | 59 % | 72 | 75 | 10.4 (1 runs) |
| B + paired OQ only | 3 | 50.3 ± 0.9 | 26.2 | 21.8 | 18.7 | 28.8 | 34.8 | 52 | 76 % | 72 | 74 | 10.3 (1 runs) |
| B + OQ not precise | 3 | 49.8 ± 0.6 | 26.5 | 21.8 | 18.9 | 29.3 | 34.7 | 48 | 80 % | 72 | 75 | 10.8 (1 runs) |

Each run: a copy of the save, the same spot in Limgrave (where the save stands), title screen, then a scripted 57 s of play: camera right 8 s, left 8 s, run
forward 10 s, right 8 s, left 8 s. Frame times are the 50 s before the last 4 s (`DM_NVN_TSV` @frame_ms rows); "1 % low" is the frame rate over the slowest 1 % of
frames. The runs were interleaved (A B C D E ... A B C ...) and each started under 42 °C. GPU at 1100 MHz in every run (`NX_GPU_MAX=1`, so its clock column is
not shown). USB watts: the charger's input with a full battery; later runs ran on battery (no reading). The "worst" column is the worst frame of the three runs
(a single 329 ms hitch in one A run).

Settings in every run: `DM_ER_TIMING=60`, no FPS cap, handheld, GSR2 (the default stand-in), `DM_VK_PSO_ASYNC=2`, RAM saver on, Vela off, no frame generation.

## 720p: what changed and what did not work

- PR #14's three instructions (`main+0x2c94d78`, `+0x2c94df4`, `+0x2c99270`) now come with `DM_ER_OUTPUT=720` (`loader.c` `elden_resolution`). The log
  says `ER resolution: handheld scene and DLSS sized for 1280x720, not 1536x864`.
- **The framebuffer must stay 1920x1080.** Our older `DM_ER_OUTPUT=720` also wrote 1280x720 into the framebuffer defaults (`main+0x4306800`). With the PR's
  patches added, the targets became 1280x720 while the composite still sampled them as 1920x1080: the 3D picture was cut and enlarged, as in 1.0.6. Without
  that write (as in the PR) the picture is whole and centred.
- **Input rectangle: `DM_VK_DLSS_IN_PCT` kept, `DM_ER_DLSS_FULL_RECT` off.** The PR's viewport tracking alternated from frame to frame between 960x540 (the
  scene) and 1280x720 (a later draw into the same target), which would flicker; the fixed share `DM_VK_DLSS_IN_PCT=50` (set by `elden_resolution`) gives
  960x540 every frame. `DM_ER_DLSS_FULL_RECT=1` stays as an option for the game's dynamic scale, where no fixed share holds. The PR's forced linear blit with
  it was not taken (it turns GSR2 off).
- **C is not native 720p.** The scene scales are shares of 1080p: native 1280x720 would be 66.7 %, which the game's scale instructions do not offer here; C
  used the nearest, 62.5 % (1200x676), and is 6 FPS slower than B.
- Picture: whole and centred in B-E (screenshots at 100, 120 and 140 s of every run, not in the repository). No border at the right or bottom.

## Tessellation (65c7013)

Logged patch-draw keys (`patch draw: size … mode …`), one run each:

| | size 1 | size 2 | size 3 |
|---|---|---|---|
| before (D) | 5 with mode 0, 3 with the quad guess 0x49 | 1 × 0x49 | 2 with mode 0 |
| after (E) | 6 × 0x49, 2 × 0x59 | 1 × 0x49 | 2 × 0x58 |

Before, the domain shader's declarations were asked for at program position 4, which a vertex + hull + domain + pixel program does not have; 7 of 11 keys
had no mode and fell back to the quad guesses or to none. After, all 11 carry the program's own mode. No broken geometry seen in the screenshots (three per run, at 100, 120 and 140 s;
the Grace ribbons and `DM_ER_FOG_QUADS` were not looked at specifically), no change in speed. `DM_VK_TESS_FIX=0` restores the old lookup.

## Integrated, dropped, open

- Commits on `elden-ring`: d2616563 (720p), 295a0840 (tessellation), 59ebd9ce (`DM_ER_DLSS_FULL_RECT` off, `DM_VK_OQ_PRECISE`), and the defaults and docs
  commit after these measurements (24 slots, launcher option, switch rows).
- Already here before: the pool trial `DM_ER_POOL_2032` (elden-native 0.27) and `DM_ER_TIMING`; the PR's CSFlipper rows were not taken (whether
  the game runs at 1.0x speed with `DM_ER_TIMING=60` below 60 FPS was not measured here). `DM_ER_RGBA8_FMTLIST` not changed (no measured reason).
- Dropped: paired OQ by default and `DM_VK_OQ_PRECISE=0` (no gain), `DM_ER_DLSS_FULL_RECT` by default (unstable rectangle), the PR's 32 slots (24 is enough
  for the ~22 submissions a frame).
- Open: `DM_ER_OUTPUT=900` is still the old framebuffer change and still broken; a native-720p scene would need a 66.7 % scale.

## Setup

AppImage built from this branch (host `nxhost_0400F5802371E000` built from the commits above, the rest from armada-1.0.13), Turnip from Mesa
26.3.1 (`mesa-vulkan-drivers-26.3.1-1.fc44.armada`), Adreno 830, start under 42 °C (CPU and GPU), room temperature, charger on for the first two rounds. No run
with the other driver.
