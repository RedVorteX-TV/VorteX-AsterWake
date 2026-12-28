#!/bin/sh
# Builds the Asterwake AppImage natively ON the aarch64 handheld (AYN Odin 3, ArmadaOS), with no Docker:
#   linux/appimage/odin-build-appimage.sh [title ID ...]      default: every game upstream supports (android/app/gradle.properties nxGames:
#                                                              the Switch 2 profiles whose readiness.tsv has a status row, the APK's list)
# The same AppDir as build-appimage.sh (read it), with these differences:
#  - the hosts are built here, natively (clang, no toolchain file), against the system's SDL3 (-DNX_SYSROOT=/usr);
#  - the fallback SDL3 is the build system's libSDL3.so.0 (used only where the target has none);
#  - spirv-val and its library go in usr/lib/spirv-tools: an image-based system (ArmadaOS) has no spirv-val, and
#    "Prepare a game" needs it (AppRun puts it on PATH only where the system has none);
#  - appimagetool is the aarch64 one (pinned like build-appimage.sh's x86_64 one).
# Run it on the host: it runs itself inside the toolbox named by NX_TOOLBOX (default: asterwake), which holds the build tools
# (clang cmake ninja-build SDL3-devel vulkan-headers libxcb-devel zlib-ng-compat-devel spirv-tools git python3).
# Output: linux/build/appimage/Asterwake-<version>-aarch64.AppImage, also copied to ~/Games/Asterwake-aarch64.AppImage (a fixed
# name, so a Steam shortcut keeps working after an update).
#
# Prepare downloads the source this AppImage names (usr/share/asterwake/source). The fork that holds these Odin changes is private,
# so the image names the upstream commit it is based on, whenever no file the packer uses differs from it (scripts/, dm/gfx/tools/,
# dm/games/, linux/tools/, dm/gfx/nvn/dmsh_chain_vk.h): the pack is then the same. Otherwise it names HEAD at NX_SOURCE_URL (which must
# then be public).
APPIMAGETOOL_VERSION=1.9.1
APPIMAGETOOL_AARCH64_SHA256=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158
RUNTIME_VERSION=20251108
RUNTIME_SHA256=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444
FONTTOOLS_VERSION=4.67.0
UPSTREAM_URL=https://github.com/Link-248/asterwake
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
HERE_GAMES="$ROOT/linux/appimage/linux-games"

# into the toolbox (the host has no compiler)
if [ ! -f /run/.containerenv ] && [ -z "$NX_IN_TOOLBOX" ]; then
  exec toolbox run -c "${NX_TOOLBOX:-asterwake}" env NX_IN_TOOLBOX=1 sh "$ROOT/linux/appimage/odin-build-appimage.sh" "$@"
fi

HERE="$ROOT/linux/appimage"; OUT="$ROOT/linux/build/appimage"; APPDIR="$OUT/AppDir"; TOOLS="$OUT/tools"
IDS="$*"; [ -n "$IDS" ] || IDS=$(sed -n 's/^nxGames=//p' "$ROOT/android/app/gradle.properties" | tr ',' ' ')
# Games built only for Linux (no Android card yet): linux/appimage/linux-games, one title ID a line (Elden Ring Tarnished Edition, from 0xm3trix/elden-native)
[ -n "$*" ] || [ ! -f "$HERE_GAMES" ] || IDS="$IDS $(grep -Eo '^[0-9A-F]{16}' "$HERE_GAMES" | tr '\n' ' ')"
[ -n "$IDS" ] || IDS=0400486024DEC000
echo "== games: $IDS"
VER=$(git -C "$ROOT" describe --tags --always 2>/dev/null | sed 's/^v//'); VER=${VER:-dev}

# Vela's FSR 4 provider for the DLSS stand-in (Elden Ring's upscaler option): fetched once (pinned commit), not committed; the hosts see it when configured
sh "$ROOT/linux/tools/fetch-vela-provider.sh" || echo "[RED] Vela's FSR 4 provider could not be fetched (network?): this image has no Vela FSR 4"
# FFmpeg's H.264 decoder (linux/build-ffmpeg.sh), linked into the hosts: without it a game that waits for a movie's picture stops there (PRAGMATA's opening)
FF="$ROOT/linux/build/ffmpeg/out"
[ -f "$FF/lib/libavcodec.a" ] && [ -f "$FF/lib/libavutil.a" ] || NX_NATIVE=1 sh "$ROOT/linux/build-ffmpeg.sh" || { echo "[RED] FFmpeg's H.264 decoder did not build"; exit 1; }
for id in $IDS; do
  echo "== host $id"
  B="$ROOT/linux/build/$id"
  [ ! -f "$B/build.ninja" ] || [ ! -f "$ROOT/dm/third_party/fsr4vk/COMMIT" ] || grep -q velafsr4 "$B/build.ninja" || cmake "$B" >/dev/null   # provider fetched after the last configure
  [ ! -f "$B/build.ninja" ] || grep -q movie_avc_ffmpeg "$B/build.ninja" || cmake -DNX_FFMPEG="$FF" "$B" >/dev/null   # configured before FFmpeg was there
  [ -f "$B/build.ninja" ] || CC=clang CXX=clang++ cmake -S "$ROOT/linux/host" -B "$B" -G Ninja -DCMAKE_ASM_COMPILER=clang -DGAME="$id" -DNX_SYSROOT=/usr -DNX_FFMPEG="$FF" >/dev/null
  ninja -C "$B" > "$B/ninja.log" 2>&1 || { grep -E "error|FAILED" "$B/ninja.log" | head -30; echo "[RED] the host did not build (all of it: $B/ninja.log)"; exit 1; }; tail -1 "$B/ninja.log"
done

rm -rf "$APPDIR"; mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib/sdl3" "$APPDIR/usr/lib/spirv-tools/bin" "$TOOLS"
for id in $IDS; do cp "$ROOT/linux/build/$id/nxhost_$id" "$APPDIR/usr/bin/"; done
cp -L /usr/lib64/libSDL3.so.0 "$APPDIR/usr/lib/sdl3/"
# spirv-val: the program under another name, and a wrapper that gives it its own library
S="$APPDIR/usr/lib/spirv-tools"
cp -L /usr/bin/spirv-val "$S/spirv-val.bin"; cp -L /usr/lib64/libSPIRV-Tools.so /usr/lib64/libSPIRV-Tools-shared.so "$S/"
printf '#!/bin/sh\nd=$(cd "$(dirname "$0")/.." && pwd)\nLD_LIBRARY_PATH="$d${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" exec "$d/spirv-val.bin" "$@"\n' > "$S/bin/spirv-val"
chmod +x "$S/bin/spirv-val" "$S/spirv-val.bin"
cp /usr/share/licenses/spirv-tools*/LICENSE "$S/LICENSE" 2>/dev/null || true

# liber_dcx.so: Elden Ring's Kraken shader archives for Prepare (shader_split.py er_decode; AppRun exports DM_ER_DCX_LIB): built here, where the compiler is,
# as ArmadaOS itself has none outside the toolbox
O="$ROOT/dm/third_party/ooz"; mkdir -p "$APPDIR/usr/lib/er_dcx"
clang++ -shared -fPIC -O2 -g0 -fno-strict-aliasing -fwrapv -fno-strict-overflow -fvisibility=hidden -w -nostdlib++ -Wl,--no-undefined -I"$O" "$O/kraken.cpp" "$O/er_dcx.cpp" -lc -lm \
  -o "$APPDIR/usr/lib/er_dcx/liber_dcx.so" || echo "[RED] liber_dcx.so did not build: Elden Ring cannot be prepared with this image"
# libdmsh_xlate.so: the shader translator as a library (linux-pack.sh lib: the .NET SDK and NuGet packages, pinned), so Prepare's shader build uses several cores
# (one with the translator program: 3 hours for PRAGMATA's 36,779 shaders against 35 minutes with six). Built once per translator source tree
XE="$ROOT/linux/build/xlate-env"; XT=$(cd "$ROOT/dm/gfx/tools" && python3 xlate_tree.py)
[ -f "$XE/xlate/$XT/libdmsh_xlate.so" ] || NX_PACK_ENV="$XE" sh "$ROOT/linux/tools/linux-pack.sh" lib || true
if [ -f "$XE/xlate/$XT/libdmsh_xlate.so" ]; then mkdir -p "$APPDIR/usr/lib/xlate/$XT"; cp "$XE/xlate/$XT/libdmsh_xlate.so" "$APPDIR/usr/lib/xlate/$XT/"
else echo "[RED] libdmsh_xlate.so did not build: Prepare's shader build runs on about one core"; fi
# Vela's FSR 4 provider (linux/tools/fetch-vela-provider.sh; GPL-3.0, AMD's weights MIT): libawvela.so in usr/lib/vela, the FSR 4.1.1 weights in usr/share/fsr4vk
# (AppRun NX_VELA_SR). Fetched before the hosts are configured, so they build their side (linux/host/vka_vela_fsr4.cpp) too; without network the image has no FSR 4
V="$ROOT/dm/third_party/fsr4vk"
if [ -f "$V/COMMIT" ]; then
  mkdir -p "$APPDIR/usr/share/fsr4vk" "$APPDIR/usr/share/licenses/vela"
  sh "$ROOT/linux/host/vela/build-awvela.sh" "$APPDIR/usr/lib/vela/libawvela.so" || echo "[RED] libawvela.so did not build: no Vela FSR 4 in this image"
  cp -r "$V/assets/fsr411" "$APPDIR/usr/share/fsr4vk/"; cp "$V"/licenses/* "$V/COMMIT.full" "$APPDIR/usr/share/licenses/vela/"
fi
cp "$HERE/AppRun" "$APPDIR/AppRun"; chmod +x "$APPDIR/AppRun"
cp "$HERE/asterwake.desktop" "$APPDIR/"
if command -v rsvg-convert >/dev/null; then rsvg-convert -w 256 -h 256 "$ROOT/android/images/logo.svg" -o "$APPDIR/asterwake.png"
else cp "$ROOT/android/app/src/main/res/drawable-nodpi/ic_launcher_foreground.png" "$APPDIR/asterwake.png"; fi
cp "$ROOT/LICENSE" "$APPDIR/" 2>/dev/null || true
cp "$ROOT/linux/README.md" "$APPDIR/README.md"
mkdir -p "$APPDIR/usr/share/licenses/ffmpeg"; cp "$ROOT/linux/build/ffmpeg/src/COPYING.LGPLv2.1" "$ROOT/linux/build/ffmpeg/src/LICENSE.md" "$APPDIR/usr/share/licenses/ffmpeg/"
mkdir -p "$APPDIR/usr/share/asterwake"; cp "$ROOT/linux/tools/asterwake-governor" "$ROOT/linux/tools/install-governor-helper.sh" "$ROOT/linux/appimage/asterwake-gpumem" "$ROOT/linux/appimage/install-gpumem-helper.sh" "$APPDIR/usr/share/asterwake/"

# the source Prepare downloads (see the top of this file)
HEAD=$(git -C "$ROOT" rev-parse HEAD)
git -C "$ROOT" fetch -q upstream 2>/dev/null || true
BASE=$(git -C "$ROOT" merge-base HEAD upstream/main 2>/dev/null || true)
# (a game.tsv whose changed lines are all comments or rows other than build / fps_decouple does not count: the rewriter reads only those rows,
# scripts/pack_android.py; the rest is the host's and the launcher's, built into this image. A game's notes, dm/games/*/*.md, do not count: no packer reads them)
packer_diff() {
  for f in $(git -C "$ROOT" diff --name-only "$BASE" HEAD -- scripts dm/gfx/tools dm/games linux/tools dm/gfx/nvn/dmsh_chain_vk.h); do
    case "$f" in
      dm/games/*/game.tsv)
        git -C "$ROOT" diff -U0 "$BASE" HEAD -- "$f" | grep -E '^[+-]' | grep -vE '^(\+\+\+|---) ' | sed 's/^[+-]//' |
          grep -qE '^(build|fps_decouple)([[:space:]]|$)' && echo "$f" ;;
      dm/games/*.md) ;;
      *) echo "$f" ;;
    esac
  done
}
# (upstream's main first, then its release branches: a fork that merged a release branch before main has it downloads that branch's public commit)
for ref in upstream/main $(git -C "$ROOT" for-each-ref --sort=-committerdate --format='%(refname:short)' 'refs/remotes/upstream/release/*'); do
  B=$(git -C "$ROOT" merge-base HEAD "$ref" 2>/dev/null) || continue
  BASE=$B; [ -z "$(packer_diff)" ] && break
done
if [ -n "$BASE" ] && [ -z "$(packer_diff)" ]; then
  SC=$BASE; SU=$UPSTREAM_URL
else
  SC=$HEAD; SU=${NX_SOURCE_URL:-}
  [ -n "$SU" ] || { echo "[RED] the packer's files differ from upstream: set NX_SOURCE_URL to a public repository that has $HEAD"; exit 1; }
fi
echo "== Prepare will download $SU at $SC"
printf 'commit %s\nurl %s\nversion %s\nchain %s\nabi %s\n' "$SC" "$SU" "$VER" \
  "$(sed -n 's/^#define DMSH_VK_CHAIN "\([0-9a-f]*\)".*/\1/p' "$ROOT/dm/gfx/nvn/dmsh_chain_vk.h")" \
  "$(sed -n 's/^#define DMSH_VK_ABI "\([0-9a-f]*\)".*/\1/p' "$ROOT/dm/gfx/nvn/dmsh_chain_vk.h")" > "$APPDIR/usr/share/asterwake/source"
# the release this image is (linux/appimage/RELEASE, tag Asterwake-<release>) and the repository whose releases the launcher checks for a newer one
# (NX_UPDATE_REPO; empty: no update check)
REL=$(tr -d '[:space:]' < "$HERE/RELEASE" 2>/dev/null)
printf 'release %s\nupdates %s\n' "${REL:-dev}" "${NX_UPDATE_REPO-RedVorteX-TV/VorteX-AsterWake}" >> "$APPDIR/usr/share/asterwake/source"
# the checkout and toolbox this image is built from, for the launcher's "Update Asterwake..." (AppRun update): a local path, written at build time only
printf 'repo %s\ntoolbox %s\n' "$ROOT" "${NX_TOOLBOX:-asterwake}" > "$APPDIR/usr/share/asterwake/build-source"
cp "$ROOT/dm/gfx/vk_android/vka_known_transitions.tsv" "$APPDIR/usr/share/asterwake/known_transitions.tsv"
cp "$HERE/launcher.py" "$HERE/launcher_core.py" "$HERE/launcher_gtk.py" "$HERE/steam_shortcut.py" "$ROOT/linux/tools/pack-src.sh" "$APPDIR/usr/share/asterwake/"
# the profiles of the games this AppImage runs (the launcher's options and recommended settings follow the host's build, not the pack's older copy)
P="$APPDIR/usr/share/asterwake/profiles"; rm -rf "$P"; mkdir -p "$P"
for h in "$APPDIR"/usr/bin/nxhost_*; do i=${h##*/nxhost_}; [ -f "$ROOT/dm/games/$i/game.tsv" ] && cp "$ROOT/dm/games/$i/game.tsv" "$P/$i.tsv"; done
F="$APPDIR/usr/share/asterwake/fonts"; mkdir -p "$F"
cp "$ROOT/dm/third_party/fonts/NotoSans-Regular-subset.ttf" "$F/standard.ttf"; cp "$ROOT/dm/third_party/fonts/OFL.txt" "$F/OFL.txt"
{ [ -x "$TOOLS/pyenv/bin/python" ] || python3 -m venv "$TOOLS/pyenv"; } && "$TOOLS/pyenv/bin/python" -m pip -q install --only-binary :all: "fonttools==$FONTTOOLS_VERSION" || true
"$TOOLS/pyenv/bin/python" "$ROOT/dm/tools/make_ext_font.py" "$F/nintendo_ext.ttf" "$ROOT/dm/third_party/fonts/NotoSans-Regular-subset.ttf" >/dev/null ||
  { rm -f "$F/nintendo_ext.ttf"; echo "[RED] nintendo_ext.ttf not made (fontTools): button icons in game text will be drawn as '?'"; }

sha256() { sha256sum < "$1" | cut -d' ' -f1; }
fetch() {
  if [ -f "$2" ]; then [ "$(sha256 "$2")" = "$3" ] && return; echo "$(basename "$2"): not the pinned file, downloading it again"; rm -f "$2"; fi
  rm -f "$2.part"; curl -fsSL -o "$2.part" "$1" || { rm -f "$2.part"; echo "[RED] $1: download failed"; exit 1; }
  got=$(sha256 "$2.part"); [ "$got" = "$3" ] || { rm -f "$2.part"; echo "[RED] $(basename "$2"): sha256 $got, expected $3"; exit 1; }
  mv "$2.part" "$2"
}
AIT="$TOOLS/appimagetool-aarch64-$APPIMAGETOOL_VERSION"; RT="$TOOLS/runtime-aarch64-$RUNTIME_VERSION"
fetch "https://github.com/AppImage/appimagetool/releases/download/$APPIMAGETOOL_VERSION/appimagetool-aarch64.AppImage" "$AIT" "$APPIMAGETOOL_AARCH64_SHA256"; chmod +x "$AIT"
fetch "https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME_VERSION/runtime-aarch64" "$RT" "$RUNTIME_SHA256"
rm -f "$OUT"/Asterwake-*-aarch64.AppImage
IMG="$OUT/Asterwake-$VER-aarch64.AppImage"
ARCH=aarch64 "$AIT" --appimage-extract-and-run --no-appstream --runtime-file "$RT" "$APPDIR" "$IMG" 2>&1 | tail -3
[ -z "$NX_NO_INSTALL" ] || { ls -la "$IMG"; exit 0; }   # (NX_NO_INSTALL=1: the image stays in linux/build/appimage)
mkdir -p "$HOME/Games"; cp "$IMG" "$HOME/Games/Asterwake-aarch64.AppImage.new"; mv "$HOME/Games/Asterwake-aarch64.AppImage.new" "$HOME/Games/Asterwake-aarch64.AppImage"
ls -la "$IMG" "$HOME/Games/Asterwake-aarch64.AppImage"
