# Building and running on the handheld itself (AYN Odin 3, ArmadaOS)

This fork builds the Linux host and its AppImage on the aarch64 handheld, with no Docker and no x86_64 PC
(`linux/appimage/odin-build-appimage.sh`). Checked on an AYN Odin 3 (Snapdragon 8 Elite, Adreno 830, 10 GB RAM plus zram)
with ArmadaOS (Fedora-based image, glibc 2.43, Mesa 26.3.1 Turnip, `VK_EXT_map_memory_placed` yes, mesh shaders no).

## One-time setup

ArmadaOS is an image-based system: the build tools go in a toolbox, not in the system.

    toolbox create -c asterwake --release 43
    toolbox run -c asterwake sudo dnf install -y clang cmake ninja-build SDL3-devel vulkan-headers \
        libxcb-devel zlib-ng-compat-devel spirv-tools git python3
    git clone <this repository> ~/src/asterwake
    git -C ~/src/asterwake remote add upstream https://github.com/Link-248/asterwake.git

## Update from the AppImage

The picker's **Update Asterwake...** (or `Asterwake-aarch64.AppImage --update`) does the steps below by itself: it fetches the
fork and upstream, lists what is new, merges it (a conflict is aborted, nothing changes, and it says so), pushes the result to
the fork, builds again in the toolbox and starts the new AppImage. It says when the shader ABI changed (then Prepare each game
again). It works for an AppImage built on this device: `odin-build-appimage.sh` records the checkout and the toolbox in the
image (`usr/share/asterwake/build-source`; `~/.config/asterwake/build-source` overrides it). Log: `~/.local/share/asterwake/update.log`.

## Build (and update) by hand

    cd ~/src/asterwake
    git pull                                       # this fork
    git fetch upstream && git merge upstream/main  # a new upstream release (resolve conflicts if any)
    linux/appimage/odin-build-appimage.sh          # default: Ocarina of Time; or give title IDs

Run it on the host: it enters the toolbox by itself. The result is copied to `~/Games/Asterwake-aarch64.AppImage`, a fixed
name, so menu entries and Steam shortcuts keep working after an update.

## What the AppImage does without help

Open it from the desktop or from its Steam shortcut `Asterwake` (`launcher_gtk.py`: GTK 4 and libadwaita are on the image; a controller drives it in Game Mode):

- **Prepare a game**: pick the `.nup` (any folder, also an SD card). The first time it downloads the pack tools of its version
  into `~/.local/share/asterwake/packer` (`linux/tools/pack-src.sh`, shipped in the image): the release's
  `asterwake-pack-tools-<commit>.tar.gz` (18 MB, 72 MB on disk: the source without any game profile and without the docs'
  pictures), else GitHub's archive of the commit without the Switch 1 profiles (138 MB, 207 MB on disk; before 2026-12-20 it
  kept everything: 549 MB). Then only the profile of the game being prepared (`asterwake-profile-<ID>.tar.gz`, 0.5-2 MB, checked
  against the release's `profiles.tsv`) into `packer/profiles/<ID>`, handed to the packer through `DM_GAMES_DIR`. The
  profiles stay in the repository: Update Asterwake... merges upstream, which keeps changing them. **Game profiles** (top of
  the window) lists the release's profiles: download others ahead (to prepare without network) or delete them; Switch 1 ones
  are behind a switch (this image runs no Switch 1 game: Peanuts Native does; such a game's card says so). The pack goes to `~/Games/Asterwake/packs/<title ID>` (a link
  to an SD card folder keeps it off the internal storage). The shader build runs on one core (no `linux-pack.sh lib` here):
  Ocarina of Time took 1 h 15 min, 42,848 shaders. It remembers the `.nup` it prepared, so Play finds it.
- **Play**: the first start of a game compiles its pipeline list before the game goes on (a black window: Ocarina of Time,
  5,596 pipelines, several minutes, once; later starts 1.6 s).
- **Add to Steam**, for Game Mode (`--steam --close-steam` from a terminal).
- **Update Asterwake...**, above.
- **Update to …** (top of the window): at each start the launcher asks GitHub for the newest release of the fork
  (`RedVorteX-TV/VorteX-AsterWake`, tags `Asterwake-<release>`; the image's `usr/share/asterwake/source` names it: lines
  `release` from `linux/appimage/RELEASE` and `updates` from `NX_UPDATE_REPO` at build time). A newer one shows the button: it
  downloads the release's AppImage beside this one, checks its size, its sha256 (from GitHub) and that it is an ELF file, puts it
  in place and offers to restart. Games, packs, saves and settings are kept. Log: `~/.local/share/asterwake/packer/update.log`;
  `NX_UPDATE_CHECK=0` turns the check off. Making a release: bump `RELEASE`, build, and attach `Asterwake-aarch64.AppImage` to a
  release tagged `Asterwake-<release>`, together with every file `linux/tools/release-assets.sh <folder>` writes from the same
  commit (the pack tools, one archive per profile, `profiles.tsv`; ~160 files, 93 MB). A release without them still prepares,
  from the whole archive.
- **GPU always at full speed** (Settings › Memory and device, `NX_GPU_MAX=1`; off by default): while the game runs the GPU
  stays at its top clock (1100 MHz on the Odin 3) through `armada-powerd`'s manual GPU clock (`org.armada.Power`, SteamOS
  Manager's `GpuPerformanceLevel1`; no root). Its `simple_ondemand` governor had dropped the GPU from 1100 to 160-342 MHz
  thousands of times (devfreq `trans_stat`), so the next heavy frame came late. The power profile is not touched. What was set
  before goes back when the game ends, also when Steam kills the whole process group (a watcher in its own session, 2-3 s).

Differences from `build-appimage.sh`: the image carries `spirv-val` (ArmadaOS has none) and puts it on `PATH` only where the
system has none; SDL3 is the system's (`/usr/lib64/libSDL3.so.0` copied as the fallback).

## Fixes this fork carries

- `linux/host/CMakeLists.txt`: the companion runtime (`aw_companion`) built and linked, as `android/host` does.
- `vka_pso.c`: `malloc_trim(0)` on Linux in place of bionic's `M_PURGE`.
- `AppRun`: Resolution presets through `NX_SCENE` (Ocarina of Time: `performance`, `medium`, `quality`); packs found behind
  links, once each; `SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1`, since an InputPlumber image's built-in pad reaches a
  program only as Steam Input's virtual pad, which SDL ignores unless Steam started it.

- `hle_codec_video.c`, `hle_fpslock.c`: the frame limit stands aside while the game's movie decoder (nn::codec, AV1) gives pictures. At a
  30 fps cap the title film and the cutscene films ran at half speed (150 pictures in 5 s against 300 at 60), out of step with their
  sound; with this 300 in 5 s at either cap.
- `AppRun`: `TU_DEBUG=nolrzfc` on the Adreno 830 (`NX_LRZ_FC=1` leaves the driver's default). With Mesa 26.3.1's LRZ fast clear,
  Ocarina of Time's sun shadow map (4096x4096, drawn once per area) came out with whole LRZ blocks missing: Castle Town's floor was a
  stepped chessboard of light and shadow. Same frame rate without it (57.5 fps either way in Castle Town).
- `vka_exec.c`: upstream v1.1.0 forces occlusion queries on Turnip with an Adreno 8xx (an Android GPU hang); not on the Linux host,
  where `DM_VK_OCCLUSION=0` played for days without one: 47.4 fps forced, 57.8 without, in Castle Town.
- `vka_memu_draw.inc`: `DM_VK_MEMU_ARG_ALIGN` defaults to 0 with Turnip on an Adreno 8xx: from the aligned copy the mesh dispatch
  arguments were sometimes read before they were written, and Hyrule Field's grass came and went.
- `linux/shim/shim_media.c`: H.264 movies and AAC sound through the system's libavcodec (FFmpeg 4-8, opened at run time; `NX_AVCODEC=0`
  off). Checked off the game only (bit-exact against ffmpeg); no Ocarina of Time movie is H.264.
- Launcher: in Game Mode gamescope gives the window no keyboard focus, so GTK drew no focus ring and the pad seemed dead: the focused
  button or row has its own mark (`aw-pad`). A pack whose shader library has the host's ABI stays playable after an update.
- `vka_tex.c`: on the Linux host, memory pressure (PSI) no longer lets the image cache evict GPU-written images (`DM_VK_IMG_GPU_PSI`,
  default 0 here); MemAvailable under 512 MiB does (`DM_VK_IMG_GPU_AVAIL_MB`). An area load's page faults (the game from the SD card,
  the RAM saver's files) passed the shrink mark with 7 GiB free; four 1280x720 targets and two others went, and the pause menu
  (inventory, save) that reads them was black: 8 of 13 runs with them gone, 0 of 9 without; forced, black at once.
- Launcher, Prepare that did nothing (1.0.1): a game file chosen outside the folders the launcher searches (`~/Games` two levels
  deep, a card's top three levels; `~/Downloads`, for one) had no card, so Prepare had no progress bar to set: `Download` made
  the packs folder and then stopped on an `AttributeError` that only stderr saw. No download, no `prepare-<ID>.log`, no message.
  Now a chosen file (`~/.config/asterwake/<ID>.nup`) always has its card, and the game being prepared gets one even without it.
  Neither window fails silently any more: every uncaught exception goes to `~/.local/share/asterwake/launcher.log` with its
  traceback, the step is stopped and a message names the log (GTK: every button and answer goes through `guard`; PyQt6: a
  `sys.excepthook`, which also keeps PyQt from aborting). `launcher.log` records each step's start (command without the script,
  pid, its log) and exit code. `systemd-inhibit` (and `kde-inhibit` in the PyQt6 window) is tried first with `true` under a
  5 s limit; one that fails or hangs (logind or polkit asking or not answering) is left out and noted in both logs. Every curl of
  a step gives up on a dead connection (30 s to connect, under 1 KB/s for 90 s; a `.curlrc` through `CURL_HOME`, which also
  reaches `linux-pack.sh setup`). A step with no output and nothing written for 60 s (`NX_PREPARE_QUIET_S`) asks: stop, or keep
  waiting (then asked again after twice as long). The PyQt6 window's Stop ended the window too (the step shared its process
  group): steps start under `setsid` now.

## Measured (Ocarina of Time, 2026-12-10)

Settings: `NX_SCENE=performance` (720p window, 3D scene fixed at 540p), SGSR 1, 30 fps cap, RAM saver, `NX_GOVERNOR=0`.
Intro and its AV1 film: 30.0 fps, frame time p50 33.33 / p95 33.58 ms; lowest MemAvailable 2.4 GB, GPU memory 1.5 GB.

Kokiri Forest outdoors, standing, 60 fps cap, ArmadaOS **Balanced** power profile (the GPU at its 1100 MHz top the whole time; in
power-saver it stops at 832 MHz), 30 one-second samples a run: 27.2-29.9 fps, GPU-bound (a step-by-step GPU profile, `DM_VK_GPUPROF`:
two 960x540 passes of about 515 draws at 5.7 ms each and two of about 280 at 4.6 ms, of 33 ms). With **Skip occlusion counts**
(`DM_VK_OCCLUSION=0`) 43.3-44.7 fps over 10 runs, the same picture; GPU occlusion culling (`DM_VK_RC_GPU=1`) alone 29.6; the shader
options (`DM_VK_PROFILE_EDITS`, `DM_VK_MESH_PAYLOAD_DIRECT`, `DM_VK_RAWLOAD`) 31.0, and their first start rebuilds the pipelines
(410 s). `TU_DEBUG=sysmem` 29.3, `TU_DEBUG=gmem` 26.2. The profile now recommends Skip occlusion counts on this GPU (`game.tsv`).

### Hitches walking through Kokiri Forest (2026-12-11)

Route: `~/asterwake-test/route.sh` walks Link for 50 s from the forest start (`DM_LOG=pso`, the `[longframe]` lines). The pipelines
themselves were not the cost: they were all in the pipeline cache (0.1-6 ms each to make). What stood in the frames:
- **The shader library read from the microSD card.** The host maps it (700 MB) and reads each shader's pages the first time a
  pipeline needs them: 100-2,700 ms frames as new areas came into view. Long frames with new pipelines: 8.7 s from the card,
  1.9-2.3 s from internal storage. `AppRun` now copies the library once to `~/.local/share/asterwake/<ID>/shlib` when the pack is on
  another file system (8 s; again when the pack's library changes; `NX_SHLIB_LOCAL=0` reads it where it is).
- **RAM saver off** (`DM_MEM_FILEBACK=0` in the game's settings): MemAvailable fell to 28-117 MiB in the 3D world, and every
  allocation waited for reclaim (a 64 MiB image block 684 ms, 1.4 s frames). With it on, at least 1.2 GB stayed free.
- **New 64 MiB image memory blocks** were allocated in the frame that needed them: now a thread of its own keeps one spare block
  ready (`vka_imgmem.c`, `DM_VK_IMGMEM_SPARE`, default 1); block time in long frames 0.4-1.4 s → 0.

Long frames over the 50 s walk, total (over 250 ms): card + RAM saver off 24.5 s (20); internal library + RAM saver on 12.2 s
(10); with the spare block too 10.0 s (6), fps avg 28.4-28.9, low 10 % 24.8-25.8 (before 23.8 / 11.1). Background pipelines
(`DM_VK_PSO_ASYNC=2`) changed nothing measurable (10.0 and 15.2 s). What remains is the game's own loading (its `ARes Loader`
threads, guest waits) and host pool placement at area changes.

Resolved 2026-12-11 (cause: the kernel's msm driver swaps GPU buffers out under memory pressure and the GPU keeps reading the old pages after swap-in, so CPU and GPU see different memory, e.g. the exposure texture stuck at its reset value; `echo N > /sys/module/msm/parameters/enable_eviction` as root gave 0 white runs of 10 against 6 of 9; the AppImage does it only while a game runs once its helper is installed: launcher button “Fix the white screen”, see README.md; the whole story, in Spanish: [pantalla-blanca-oot.md](pantalla-blanca-oot.md)). Before: in some runs the 3D scene goes white outdoors a few seconds after the load and stays white (the HUD right, the
scene faint under it: over-exposed). Kokiri Forest standing still, shot at 100 s (`~/asterwake-test/idle.sh`), 2026-12-10:
- Before `DM_VK_IMG_GPU_PSI` defaulted to 0 on Linux: white in about 13 of 22 runs. With it: white in 8 of 29. Forcing the old
  behaviour (`DM_VK_IMG_GPU_PSI=1`) gives white in 3 of 3. Then about 20 GPU-written targets are evicted at the load (240x135, 480x270,
  640x360 and 960x540 DEPTH32F and RGBA16F-sized ones among them) and come back as zeros. So lost target content is enough to cause it,
  but the remaining white runs evict nothing (no `evicted under memory pressure` line).
- Ruled out: the two 1x1 RGBA32F linear textures that are copied back for the CPU (copies of GPU-written 1x1s at the load, values
  about `1 1.015 6..19 20`, likely the game's GPU-load profiler). They hold the same values in white and right runs. Uploading the
  CPU's writes to them even when the edge hashes call them unchanged made it worse (white in 4 of 6), and never uploading them
  (`DM_VK_WB_FOLLOW=0`) gave 3 of 3 right, which says nothing at this rate.
- Earlier: the textures the full-screen passes read have the same statistics in white and right runs (`DM_VK_TEX_STATS`), and
  `DM_VK_NANSCAN` reports every R11G11B10F target as NaN in both. Leaving the area and coming back is untested.
