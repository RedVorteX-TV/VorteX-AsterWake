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

Open it from the desktop (zenity picker; PyQt6 is not on the image):

- **Prepare a game**: pick the `.nup` (any folder, also an SD card). The first time it downloads the source of its version
  and the pack tools into `~/.local/share/asterwake/packer`; the pack goes to `~/Games/Asterwake/packs/<title ID>` (a link
  to an SD card folder keeps it off the internal storage). The shader build runs on one core (no `linux-pack.sh lib` here):
  Ocarina of Time took 1 h 15 min, 42,848 shaders. It remembers the `.nup` it prepared, so Play finds it.
- **Play**: the first start of a game compiles its pipeline list before the game goes on (a black window: Ocarina of Time,
  5,596 pipelines, several minutes, once; later starts 1.6 s).
- **Add to Steam**, for Game Mode (`--steam --close-steam` from a terminal).
- **Update Asterwake...**, above.

Differences from `build-appimage.sh`: the image carries `spirv-val` (ArmadaOS has none) and puts it on `PATH` only where the
system has none; SDL3 is the system's (`/usr/lib64/libSDL3.so.0` copied as the fallback).

## Fixes this fork carries

- `linux/host/CMakeLists.txt`: the companion runtime (`aw_companion`) built and linked, as `android/host` does.
- `vka_pso.c`: `malloc_trim(0)` on Linux in place of bionic's `M_PURGE`.
- `AppRun`: Resolution presets through `NX_SCENE` (Ocarina of Time: `performance`, `medium`, `quality`); packs found behind
  links, once each; `SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1`, since an InputPlumber image's built-in pad reaches a
  program only as Steam Input's virtual pad, which SDL ignores unless Steam started it.

## Measured (Ocarina of Time, 2026-12-10)

Settings: `NX_SCENE=performance` (720p window, 3D scene fixed at 540p), SGSR 1, 30 fps cap, RAM saver, `NX_GOVERNOR=0`.
Intro and its AV1 film: 30.0 fps, frame time p50 33.33 / p95 33.58 ms; lowest MemAvailable 2.4 GB, GPU memory 1.5 GB.
The 3D world is not measured yet.
