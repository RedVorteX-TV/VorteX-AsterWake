<p align="center"><img src="android/images/asterwake-icon.png" alt="Asterwake's drone on a starfield" width="144"></p>

<h1 align="center">VorteX Asterwake</h1>

<p align="center">Asterwake for <b>ArmadaOS on the AYN Odin 3</b>: Switch 2 games from your own dumps, running natively on
Linux ARM as one AppImage.<br>
A fork of <a href="https://github.com/Link-248/asterwake">Link-248/asterwake</a> by RedVorteX-TV.</p>

<p align="center"><b><a href="https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.14">Download VorteX Asterwake 1.0.14 (AppImage)</a></b> ·
<a href="#install">Install</a> · <a href="#what-this-fork-adds">What this fork adds</a> · <a href="linux/ODIN.md">Build on the Odin</a> ·
<a href="https://github.com/RedVorteX-TV/vortex-asterwake/releases">All releases</a> · <a href="README.es.md">Español</a></p>

> [!NOTE]
> Unofficial and experimental. Not affiliated with Nintendo, and not an official Asterwake build: report problems with
> this AppImage here, not upstream. No game dumps, firmware, keys or complete translated shader libraries are included:
> use your own dump, made from your own console. [More](docs/players/about.md).

## What it is

[Asterwake](https://github.com/Link-248/asterwake) runs Switch 2 games on Android without emulating hardware: the game's
own ARM64 code runs on the CPU, Asterwake supplies the system services it calls, and its graphics are translated to Vulkan.
Upstream's Linux host is experimental and built in Docker on an x86_64 PC.

VorteX Asterwake takes that Linux host and makes it a daily driver on the Odin 3 with ArmadaOS: it is built **on the
handheld itself**, ships as one AppImage with a controller-friendly launcher and a Steam shortcut for Game Mode, and
carries the fixes and settings measured on the Odin 3 (Snapdragon 8 Elite, Adreno 830, Mesa Turnip). It follows
upstream: every upstream release is merged in (currently **upstream 1.1.0**).

## Install

**You need** an AYN Odin 3 with ArmadaOS (other Snapdragon handhelds on a desktop Linux with Turnip may work, untested)
and your own dump of the game as a `.nup` file.

1. Download `Asterwake-aarch64.AppImage` from the [release](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.14),
   put it in `~/Games/` and make it executable (`chmod +x ~/Games/Asterwake-aarch64.AppImage`).
2. Open it from Desktop Mode. The first time, press **Fix the white screen** (it asks for your password once; see
   [below](#what-this-fork-adds)).
3. **Add to Steam** creates the *Asterwake Launcher* shortcut, so it can be used from Game Mode with the controller.
4. **Prepare a game**: pick the `.nup` (any folder, an SD card too). The first time it downloads the pack tools. The pack
   goes to `~/Games/Asterwake/packs/<title ID>`. The shader step runs on the handheld and takes a while: Ocarina of Time
   took 1 h 15 min (42,848 shaders). Keep it on the charger.
5. **Play**. The first start of a game compiles its pipelines (a black window for several minutes, once; Ocarina of Time
   5,596 pipelines). Later starts take a couple of seconds.

**Updating:** the launcher's **Update Asterwake...** fetches this fork and upstream, merges what is new, builds again on
the handheld and starts the new AppImage (for an AppImage built on the device, see [ODIN.md](linux/ODIN.md#update-from-the-appimage)).
If the shader format changed it tells you to Prepare each game again.

## What this fork adds

**Launcher (GTK 4, works with the controller)**

- Prepare, Play, **Add to Steam** and **Update Asterwake...** from one window; in Game Mode the focused button carries
  its own mark, since gamescope gives the window no keyboard focus.
- **Recommended settings for the Odin 3** written for every game before its first start.
- **Game language**: the system's by default (`es_ES` gives Spanish), or per game from the **Language** button on its card.
- **Resolution presets** (`performance`, `medium`, `quality` for Ocarina of Time).
- **GPU always at full speed** (Settings › Memory and device, off by default): keeps the GPU at 1100 MHz while a game
  runs through ArmadaOS's power daemon, no root. The default governor dropped it to 160-342 MHz thousands of times, so the
  next heavy frame came late. Everything goes back when the game ends.
- A game file whose name has no title ID is recognised from its NUP header.
- Steam Input's virtual pad is seen outside Steam too.
- Prepare no longer stops silently: every step goes to `launcher.log`, a step silent for 60 s asks whether to wait, and the
  launcher tells you when this fork has a newer release.

**Elden Ring Tarnished Edition (experimental)**

- The profile and renderer fixes of [0xm3trix/elden-native](https://github.com/0xm3trix/elden-native) (up to 0.23), on
  ArmadaOS: Kraken shader archives for Prepare, Turnip fixes, the on-screen keyboard for the character name.
- **Whole, centred 3D picture**: the DLSS stand-in reads the area the game really renders (upstream's dynamic scale came out
  cut and enlarged here). **3D resolution** 50 % (960×540, default), 62.5, 75, 87.5 or 100 % of 1080p in Game settings.
- **720p output** (new in 1.0.14): the scene and the upscaler at 1280×720, a little softer. With the 24 GPU submission slots that are now the
  default, our 60 FPS uncapped test went from 48.4 to 52.7 FPS.
- **Frame rate**: 30 FPS, *60 FPS capped at 40* (a steady 40) or the experimental 60.
- **[Vela](https://github.com/zrprod9-cmyk/vela) on the NPU** (needs the Vela Decky plugin with its NPU package):
  - *Upscaler: FSR 4 (Vela, NPU)*: AMD's FSR 4.1.1 network instead of GSR2, run on the Hexagon NPU (about 4 ms, no
    fallbacks in our runs), clearly sharper grass and leaves at the same frame rate. *FSR 4 at 900p* is a bit faster;
    *FSR 4 Fast* runs on the GPU for now.
  - *Vela FrameGen (NPU) with the game's motion vectors*: Vela's frame generation fed with Elden Ring's own motion vectors
    and depth (taken from its DLSS call) instead of estimated optical flow: about 70-80 FPS shown from a 40 FPS game.
  - Without Vela: *ZeroFG frame generation (2×)*, on the GPU, no Lossless.dll needed.
- Only update 1.0.1 of the game is supported. Details and measurements: [notes](dm/games/0400F5802371E000/README.md).

**PRAGMATA (new in 1.0.14, EXPERIMENTAL)**

> [!WARNING]
> Tested from the opening movie to the station's first rooms, a few minutes of play. **It runs at 20-26 FPS** walking (60 at the
> title). Combat and the rest of the game are untested.

- Memory layout, low-RAM settings and shader tables from [KintsugiVK/pragmata-android-lab](https://github.com/KintsugiVK/pragmata-android-lab)
  (MIT), with the same Vela FSR 4 and FrameGen options as Elden Ring. Update **v196608** only. Notes, in Spanish:
  [ODIN-VELA.md](dm/games/0400C76024710000/ODIN-VELA.md).

**Fixes**

- **White 3D scene in Ocarina of Time** (resolved): the kernel's `msm` driver swapped GPU buffers out under memory
  pressure and the GPU kept reading the old pages. The **Fix the white screen** helper turns that off only while an
  Asterwake game runs: 6 of 9 runs white before, 0 of 10 after. The whole investigation, in Spanish:
  [pantalla-blanca-oot.md](linux/pantalla-blanca-oot.md).
- **Black pause menu**: memory pressure no longer throws away images the GPU drew (8 of 13 runs black before, 0 of 9 after).
- **Castle Town's chessboard floor**: Turnip's LRZ fast clear lost blocks of the sun's shadow map; turned off on the
  Adreno 830 at the same frame rate.
- **Hyrule Field's grass coming and going**: mesh draw arguments are no longer read before they are written on Adreno 8xx.
- **Cutscenes at half speed** with a 30 fps cap: the frame limit stands aside while the game's movie plays.
- **H.264 movies and AAC sound** through the system's FFmpeg (upstream's Linux host had none).
- **Pipeline cache saved during play** every 60 s, for every game: Steam's exit cut the save at exit short, so a big cache
  lost what each session compiled.

**Performance**

- **Fewer hitches walking around**: the shader library is copied off the microSD card to internal storage once, and a
  spare 64 MiB image memory block is kept ready. Long frames over a 50 s Kokiri Forest walk: 24.5 s → 10.0 s.
- **Skip occlusion counts** on the Adreno 830 (upstream 1.1.0 forces them on for Android): Kokiri Forest 27-30 → 43-45 fps,
  Castle Town 47.4 → 57.8 fps.
- **Lower vegetation detail** skips the compute work of the cut plant draws.
- **Mario Kart World**: background pipelines and in-play cache saves recommended on the Odin 3 (its first races compile
  about 1,300 pipelines).

## Games

The AppImage builds every game upstream supports (13 Switch 2 profiles) plus Elden Ring Tarnished Edition and PRAGMATA. The untested ones carry the host options measured
with Ocarina of Time on the Odin 3.

| Game | On the Odin 3 |
|---|---|
| The Legend of Zelda: Ocarina of Time (`0400486024DEC000`) | Tested: 43-45 fps standing in Kokiri Forest and about 58 in Castle Town with a 60 fps cap; 28-29 fps average on a 50 s walk at the 30 fps cap ([notes](dm/games/0400486024DEC000/README.md)) |
| ELDEN RING Tarnished Edition (`0400F5802371E000`) | Experimental, tested: steady 40 FPS (40 cap), FSR 4 on the NPU 37.6-40 FPS, about 70 shown with Vela FrameGen ([notes](dm/games/0400F5802371E000/README.md)) |
| PRAGMATA (`0400C76024710000`) | Experimental: movie, menus, intro and first rooms; 20-26 FPS walking ([notes, in Spanish](dm/games/0400C76024710000/ODIN-VELA.md)) |
| Mario Kart World (`0400C3F00006E000`) | Tuned for the Odin 3 (background pipelines, cache saves) |
| Donkey Kong Bananza, Fire Emblem Fortune's Weave, Pokémon Pokopia, Star Fox, Mario Tennis Fever, Fast Fusion, Hyrule Warriors: Age of Imprisonment, Kirby Air Riders, Super Mario Bros. Wonder (Switch 2 Edition), Splatoon Raiders and the rest of the [games table](dm/games/README.md#games) | Built, not tested on the Odin 3 yet |

## Measured on the Odin 3

Ocarina of Time, ArmadaOS Balanced profile, Turnip (Mesa 26.3.1). Single changes against the same build without them;
details in [ODIN.md](linux/ODIN.md#measured-ocarina-of-time-2026-12-10).

| Change | Without | With | Where |
|---|---:|---:|---|
| Skip occlusion counts | 27.2-29.9 fps | 43.3-44.7 fps | Kokiri Forest, 60 fps cap |
| Occlusion counts off after the 1.1.0 merge | 47.4 fps | 57.8 fps | Castle Town |
| Library off the SD card + spare memory block | 24.5 s of long frames | 10.0 s | 50 s Kokiri Forest walk |
| White-screen fix | 6 of 9 runs white | 0 of 10 | Kokiri Forest |
| LRZ fast clear off | 57.5 fps | 57.5 fps | Castle Town, correct floor |

## Building and docs

- [linux/ODIN.md](linux/ODIN.md): building and updating on the handheld itself (a toolbox, `linux/appimage/odin-build-appimage.sh`),
  every fix this fork carries and the measurements.
- [linux/README.md](linux/README.md): the Linux host, the AppImage, the GPU memory and CPU governor helpers.
- [Upstream Asterwake](https://github.com/Link-248/asterwake): the Android app, its guides and releases.
  [ASTERWAKE.md](ASTERWAKE.md) and [docs/agents](docs/agents/README.md) cover the code.

## Releases

- **[1.0.14](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.14)** (2026-12-28): Elden Ring at 720p and 24 GPU submission slots, tessellation fix, smaller Prepare
  download with a *Game profiles* page, saves copied before an update or Prepare, Mario Kart World 1.9.0 (not played) and
  **PRAGMATA, experimental** (20-26 FPS in the first rooms). Fixed: Prepare for PRAGMATA (its DLC is read, all 36,779 shaders build), Prepare uses several cores for shaders, Elden Ring closing when Melina's cutscene is skipped (from elden-native 0.25), and Prepare
  stopping with `No module named pip` after an ArmadaOS update (it now has its own Python 3.14 and repairs itself).
- **[1.0.13](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.13)** (2026-12-18): **Elden Ring Tarnished Edition** (experimental): elden-native 0.23,
  3D resolution options, 40 FPS mode, Vela's FSR 4 on the NPU, Vela FrameGen with the game's motion vectors and ZeroFG.
  Versions 1.0.2 to 1.0.12 were test builds on the way and were not published.
- **[1.0.1](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.1)** (2026-12-13): Prepare no longer fails silently; update check against this fork's releases.
- **[1.0.0](https://github.com/RedVorteX-TV/vortex-asterwake/releases/tag/Asterwake-armada-1.0.0)** (2026-12-12): the first
  release, on upstream 1.1.0. The AppImage built on the Odin 3 with every supported game, the controller launcher and
  Steam shortcut, the white-screen fix, Odin 3 settings for every game, GPU at full speed, game language, H.264/AAC, and
  the hitch and occlusion work above.

## Licence and credits

The Android app is **GPL-3.0-or-later** as a whole; the full notices are in [android/NOTICE.md](android/NOTICE.md) and
[dm/third_party](dm/third_party/README.md), and the GPL text in [LICENSE](LICENSE). nxnative's own files keep their MIT
licence ([LICENSE-MIT](LICENSE-MIT)), and other
third-party code keeps its own. Each release's source is tagged with its version.

**This fork:** RedVorteX-TV, with [Claude](https://claude.ai) (Anthropic) as co-developer through Claude Code: it wrote and
measured most of the Linux and Odin 3 work with RedVorteX-TV, and its commits carry `Co-Authored-By: Claude`.

**Built on** [nxnative](https://github.com/seedds/nxnative) by seedds (MIT), through
[Banana Native](https://git.eden-emu.dev/moceure/BananaNative) and its contributors (listed below).

**Code from:** [Peanuts Native](https://github.com/igawa6/peanuts-native) and [Eden Duo](https://github.com/igawa6/eden-duo)
by igawa6 (with the [companion packages](https://github.com/igawa6/eden-duo-companions)),
[Ryujinx](https://github.com/Ryujinx/Ryujinx), [d2r-mobile](https://github.com/jhaizhou-ops/d2r-mobile),
[lsfg-vk](https://lsfg-vk.dev), [Eglantine](https://github.com/djihads80/eglantine),
[switch2mac](https://github.com/azmasm/switch2mac), [Hokkaido](https://github.com/pavelgajdo/Hokkaido),
[Anka Native](https://github.com/EddizEge/AnkaNative), [Swap2-Native](https://github.com/mamcjr/Swap2-Native),
[MacNativeGames](https://github.com/ly05010419/MacNativeGames), [plumber-racer-2](https://github.com/cheemu21/plumber-racer-2),
[nx2android](https://github.com/shirai91/nx2android), [deko3d](https://github.com/devkitPro/deko3d),
[AstralChain-Dynamic-FPS](https://github.com/yogesh1239/AstralChain-Dynamic-FPS), SciresM and Kaphotics (DRPF),
[mkw-recomp](https://github.com/adriadam10/mkw-recomp), Hookshot by NotRexed,
[dkb-pc-recomp](https://github.com/Lucas-blip-png/dkb-pc-recomp), [Recompia](https://github.com/Dittobyte/Recompia),
Qualcomm's [Snapdragon GSR](https://github.com/SnapdragonStudios/snapdragon-gsr), AMD's
[FidelityFX](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) and [Mesa](https://gitlab.freedesktop.org/mesa/mesa)
(the bundled Turnip is Asterwake's own [build](android/tools/thor-turnip/universal/build-universal.sh)).

**Bundled libraries:** CPython, Capstone, LZ4, Zstandard, SPIRV-Tools, the .NET runtime, libvpx, dav1d, stb, JSON for
Modern C++, unordered_dense, BC and ASTC decoders, Noto Sans, the Vulkan headers and the
[Bitcount](https://github.com/petrvanblokland/TYPETR-Bitcount) font.

**Findings and formats from:** [kartnative](https://github.com/pahorema/kartnative),
[NX2navi-Trainer](https://github.com/Miragui/NX2navi-Trainer), [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere),
[zbic](https://github.com/kinnay/zbic), [nup](https://github.com/a55uka/nup), [NSP Box](https://github.com/smarkyie/NSP-Box),
[ard-tools](https://github.com/roccodev/ard-tools), [xc3_lib](https://github.com/ScanMountGoat/xc3_lib) and
[FPSLocker Warehouse](https://github.com/masagrator/FPSLocker-Warehouse).

Thanks to all of them, and to everyone who reported issues or sent pull requests.

<details>
<summary>Upstream contributors</summary>

<!-- contributors:start -->
[1982tito](https://git.eden-emu.dev/1982tito), [aidankinzett](https://git.eden-emu.dev/aidankinzett), [Amost-](https://github.com/Amost-), [blasteryui](https://git.eden-emu.dev/blasteryui), [casual-goon](https://git.eden-emu.dev/casual-goon), [Cer0-D](https://github.com/Cer0-D), [cr1stian](https://git.eden-emu.dev/cr1stian), [dopper](https://git.eden-emu.dev/dopper), [drew2388](https://git.eden-emu.dev/drew2388), [endSly](https://git.eden-emu.dev/endSly), [FrenklinFish](https://git.eden-emu.dev/FrenklinFish), [huahuahuahuahuahuahuahua](https://github.com/huahuahuahuahuahuahuahua), [iH8Ecchi](https://git.eden-emu.dev/iH8Ecchi), [inazuma2k8](https://git.eden-emu.dev/inazuma2k8), [ishtiaq156](https://github.com/ishtiaq156), [ligne12](https://github.com/ligne12), [loganrennick](https://git.eden-emu.dev/loganrennick), [lsmsmx](https://github.com/lsmsmx), [miol7s.h](https://git.eden-emu.dev/miol7s.h), [mleo2003](https://github.com/mleo2003), [MOHAMM3DX](https://git.eden-emu.dev/MOHAMM3DX), [nebadasSwifty](https://git.eden-emu.dev/nebadasSwifty), [nevercholt](https://git.eden-emu.dev/nevercholt), [Omnicrash](https://git.eden-emu.dev/Omnicrash), [P1R4N351](https://git.eden-emu.dev/P1R4N351), [parsifal295](https://github.com/parsifal295), [pyrodonkey](https://git.eden-emu.dev/pyrodonkey), [racerx](https://git.eden-emu.dev/racerx), [Raphix91](https://github.com/Raphix91), [sabogalc](https://git.eden-emu.dev/sabogalc), [ts-miller](https://git.eden-emu.dev/ts-miller), [v0lumehi](https://github.com/v0lumehi), [vscunha](https://git.eden-emu.dev/vscunha), [Wick3dPhant0m](https://git.eden-emu.dev/Wick3dPhant0m), [wraphs](https://git.eden-emu.dev/wraphs)
<!-- contributors:end -->

</details>

Only use games you own. Don't ask for games, keys or dumps.
