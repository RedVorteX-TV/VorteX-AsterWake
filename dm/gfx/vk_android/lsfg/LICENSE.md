# License of this folder: GPL-3.0-or-later

The optional Hexagon backend uses 14 unmodified host files in `hexagon/` from
[DroidDeck 174833d](https://github.com/Droid-Deck/DroidDeck/tree/174833df740d93871a39d3d227bb2993a79a392f/app/src/main/cpp/framegen/lsfg/npu)
by daniel-h-0 and contributors, excluding the compositor-specific pipe. The corresponding
[lsfg-hexagon source](https://github.com/daniel-h-0/lsfg-hexagon/tree/a931d0b05e6b8ed8520fa049ba0417f491e493a2)
includes the DSP implementation and its build script. The Vulkan bridge in `lsfg_hex.c`
targets the Tier 2 protocol. The HUD protection option uses the [BacterIA model](https://github.com/Droid-Deck/DroidDeck/blob/174833df740d93871a39d3d227bb2993a79a392f/docs/third-party/bacteria/README.md)
by hy300leosquizz-ctrl, distributed under the [MIT license](../../../../android/app/src/main/assets/licenses/BacterIA.txt). The flow presets and thermal policy draw on
[DroidDeck's frame generator](https://github.com/Droid-Deck/DroidDeck/tree/174833df740d93871a39d3d227bb2993a79a392f/app/src/main/cpp/framegen/lsfg).
The application reads model parameters from the player's own Lossless.dll.

The original GPU backend is a C port of the Lossless Scaling frame generation (LSFG) of [Eden](https://git.eden-emu.dev/eden-emu/eden)
(`src/video_core/frame_gen/{lossless_dll,lsfg_translate}.cpp`, `src/video_core/renderer_vulkan/present/{frame_gen_pacer,lsfg_*}.cpp`), which builds on
[lsfg-vk](https://github.com/PancakeTAS/lsfg-vk). Both are licensed GPL-3.0-or-later, and so is this folder: each file keeps its SPDX copyright lines
(Eden Emulator Project 2026, lsfg-vk 2025). The full license text is [COPYING](COPYING).

The rest of nxnative is MIT ([LICENSE](../../../../LICENSE)). The Android host links these files by default (`NX_LSFG`, `android/host/CMakeLists.txt`), and a
`libnxhost.so` or APK built with them is a combined work under GPL-3.0-or-later as a whole; see [android/NOTICE.md](../../../../android/NOTICE.md). Built with
`-DNX_LSFG=OFF` (Gradle `-PnxLsfg=false`), none of this folder is in it.

The shaders are not here and never are: they are read at run time from the user's own copy of `Lossless.dll` (Lossless Scaling, proprietary), which is not part of
this repository or of any APK.

| File | From Eden |
|---|---|
| `lsfg_dll.c` | `frame_gen/lossless_dll.cpp`, `frame_gen/lsfg_translate.cpp` (no translated-module cache) |
| `lsfg_pacer.c` | `present/frame_gen_pacer.cpp` |
| `lsfg_chain.c` | `present/lsfg_common.cpp`, `lsfg_chain.cpp`, `lsfg_mipmaps.cpp`, `lsfg_alpha.cpp`, `lsfg_beta.cpp`, `lsfg_gamma.cpp`, `lsfg_delta.cpp`, `lsfg_generate.cpp` |
| `lsfg.h` | the headers of those |
