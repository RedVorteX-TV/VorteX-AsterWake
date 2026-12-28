#!/bin/sh
# Prepares a game pack on aarch64 (or x86_64) Linux with the same packer the Android app and the Mac use (scripts/pack_android.py):
# the code rewrite (Python, Capstone 5, lz4, zbic) and the Vulkan shader library (the translator's portable .NET dlls under the .NET 10
# runtime, SPIRV-Tools' spirv-val). Everything it installs stays in one folder, no root needed.
#   linux/tools/linux-pack.sh setup                     once: <env>/python and <env>/venv (Python 3.14 and its packages), <env>/dotnet (.NET 10 runtime), the translator wrapper
#   linux/tools/linux-pack.sh lib                       optional, once per source tree: the translator as a library, so shaders use every core
#   linux/tools/linux-pack.sh dcx                       optional: builds liber_dcx.so (Elden Ring's Kraken shader archives; packing does it when needed)
#   linux/tools/linux-pack.sh <game.nup or dump folder> [pack_android.py options]
#                                                       the pack goes to <title ID>-work/android-pack beside the game file (the launcher's
#                                                       picker finds it under ~/Games); shaders take minutes (Mario Kart World: 11,603)
# NX_PACK_ENV: the environment folder (default ~/.local/share/asterwake/packer). Needs python3 (3.12+, for the source digest only: packing runs on the
# environment's own Python), curl, spirv-val on PATH (Ubuntu/Debian: spirv-tools) and a checkout of this repository (this script's own).
# The pins setup downloads, each checked against its hash before use (bump: the asset digests of github.com/astral-sh/python-build-standalone/releases, and the
# runtime's linux tar.gz in builds.dotnet.microsoft.com/dotnet/release-metadata/10.0/releases.json). The Python packages are exact versions, wheels only,
# not hash-checked.
# The environment has its own Python, never the system's: a venv of the system's Python breaks when an OS update brings a new one (its packages stay in
# lib/python<old>: "No module named pip"), and lz4 has no wheel for a new Python for months. Bump it only to a version every one of PACKAGES has wheels for
PYTHON_VERSION=3.14.11
PYTHON_RELEASE=20261215
PYTHON_ARM64_SHA256=0d5e1d3b73331d78d11d2d8653f20fb6efb1ac2fac62845cd7fdd87dc2da2758
PYTHON_X64_SHA256=af8720bd1e0d71d84f3da6cbf0d8ac93fc1bc381e868f173c880a3f134bd0b19
PACKAGES="capstone==5.0.9 lz4==4.4.5 zbic==1.0.1.post1"
DOTNET_VERSION=10.0.15   # (the runtime, glibc only: Microsoft's linux-arm64 and linux-x64 archives)
DOTNET_ARM64_SHA512=e2e8b907d9eb6c239cccf5c1fe67fd9a72c56fddccedca9ba41c8a53ff034293b335fdd9f7ab504f09bf7b3f165e0d14e34fc9ea1f06cc0e86d0dfb06d274b6a
DOTNET_X64_SHA512=a90177d75bc891f71aa814dde3bcf76a356f5a506824669f1891754457954a3d13b72f3ca04c98fa0fe588514a5a781f8a87b17930ee802105c14f9edb28318a
# lib: the .NET 10 SDK that compiles the translator library (the same releases.json, the release of the runtime above), and clang to link it
DOTNET_SDK_VERSION=10.0.404
DOTNET_SDK_ARM64_SHA512=3533a3869da219cac45c567aadac3d8e96cdf1c6a04fe1c1d5fdeefea5d45af8424488f0144730d11b4a751f7ad546fb11e4c2b2725cd8401efee726711f8f11
DOTNET_SDK_X64_SHA512=577d0eb17fec33d029104c5c63a1ab0accc3e28776274abef2218dbac5af18d2109b5406d26b31d76f5c245215e3ba0926a94c20246c672c41847c9e1eb1dc50
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ENV=${NX_PACK_ENV:-${XDG_DATA_HOME:-$HOME/.local/share}/asterwake/packer}
XBIN="$ROOT/dm/gfx/tools/dmsh_xlate_bin"
WRAP="$XBIN/dmsh_xlate-linux"   # (beside the dlls: vk_android_build.py checks the dlls next to the translator it is given)

# The CPU's .NET name: arm64 or x64
rid() {
  case $(uname -m) in
    aarch64|arm64) echo arm64 ;;
    x86_64) echo x64 ;;
    *) echo "[RED] $(uname -m): there is no pinned .NET for this CPU" >&2; exit 1 ;;
  esac
}

# fetch <url> <file> <256|512> <hash>: the download goes to <file>.part and is renamed only when its hash is the pin, else it is deleted and the
# script stops (exit, not set -e: setup also runs from a || list)
digest() { if command -v "sha$1sum" >/dev/null; then "sha$1sum"; else shasum -a "$1"; fi | cut -d' ' -f1; }
fetch() {
  rm -f "$2.part"; curl -fsSL --retry 3 -o "$2.part" "$1" || { rm -f "$2.part"; echo "[RED] $1: download failed"; exit 1; }
  got=$(digest "$3" < "$2.part"); [ "$got" = "$4" ] || { rm -f "$2.part"; echo "[RED] $(basename "$2"): sha$3 $got, expected $4"; exit 1; }
  mv "$2.part" "$2"
}

# True when the environment's Python runs with its packages and pip: that the file is there says nothing, it can be a link to a system Python that changed
venv_ok() { "$ENV/venv/bin/python" -c 'import capstone, lz4.block, zbic, pip' >/dev/null 2>&1; }

setup() {
  mkdir -p "$ENV"
  if ! venv_ok; then
    [ ! -e "$ENV/venv" ] || echo "the Python environment does not run here (an OS update changed the system's Python, or it is not whole): making it again"
    rm -rf "$ENV/venv" "$ENV/pip" "$ENV/get-pip.py"
    if ! "$ENV/python/bin/python3" -c '' 2>/dev/null || [ "$(cat "$ENV/python/.pin" 2>/dev/null)" != "$PYTHON_VERSION+$PYTHON_RELEASE" ]; then
      a=$(rid); [ $a = arm64 ] && { h=$PYTHON_ARM64_SHA256; m=aarch64; } || { h=$PYTHON_X64_SHA256; m=x86_64; }
      fetch "https://github.com/astral-sh/python-build-standalone/releases/download/$PYTHON_RELEASE/cpython-$PYTHON_VERSION%2B$PYTHON_RELEASE-$m-unknown-linux-gnu-install_only_stripped.tar.gz" "$ENV/python.tar.gz" 256 "$h"
      rm -rf "$ENV/python.part"; mkdir "$ENV/python.part"; tar -xzf "$ENV/python.tar.gz" -C "$ENV/python.part" --strip-components=1; rm -f "$ENV/python.tar.gz"
      "$ENV/python.part/bin/python3" -c '' || { rm -rf "$ENV/python.part"; echo "[RED] the pinned Python does not run on this system"; exit 1; }
      echo "$PYTHON_VERSION+$PYTHON_RELEASE" > "$ENV/python.part/.pin"; rm -rf "$ENV/python"; mv "$ENV/python.part" "$ENV/python"
    fi
    "$ENV/python/bin/python3" -m venv "$ENV/venv" || { rm -rf "$ENV/venv"; echo "[RED] the Python environment was not made"; exit 1; }
  fi
  "$ENV/venv/bin/python" -m pip -q install --only-binary :all: $PACKAGES
  if [ ! -x "$ENV/dotnet/dotnet" ] || ! "$ENV/dotnet/dotnet" --list-runtimes | grep -q '^Microsoft.NETCore.App 10\.'; then
    a=$(rid); [ $a = arm64 ] && h=$DOTNET_ARM64_SHA512 || h=$DOTNET_X64_SHA512
    # (ldd names musl on musl systems; /lib/ld-musl-* only counts without ldd, as glibc systems can have musl installed beside)
    if (ldd --version 2>&1 || true) | grep -qi musl || { ! command -v ldd >/dev/null && ls /lib/ld-musl-* >/dev/null 2>&1; }; then
      echo "[RED] musl is not supported by the pinned .NET runtime"; exit 1
    fi
    fetch "https://builds.dotnet.microsoft.com/dotnet/Runtime/$DOTNET_VERSION/dotnet-runtime-$DOTNET_VERSION-linux-$a.tar.gz" "$ENV/dotnet.tar.gz" 512 "$h"
    rm -rf "$ENV/dotnet.part"; mkdir "$ENV/dotnet.part"; tar -xzf "$ENV/dotnet.tar.gz" -C "$ENV/dotnet.part"; rm -f "$ENV/dotnet.tar.gz"
    [ -x "$ENV/dotnet.part/dotnet" ] || { rm -rf "$ENV/dotnet.part"; echo "[RED] the .NET archive has no dotnet at its root"; exit 1; }
    rm -rf "$ENV/dotnet"; mv "$ENV/dotnet.part" "$ENV/dotnet"
  fi
  printf '#!/bin/sh\n# The shader translator on Linux (linux/tools/linux-pack.sh): the portable dlls beside this script under the .NET 10 runtime\nexec "${DOTNET_ROOT:-%s}/dotnet" "$(dirname "$0")/dmsh_xlate.dll" "$@"\n' "$ENV/dotnet" > "$WRAP"
  chmod +x "$WRAP"
  command -v spirv-val >/dev/null || echo "[RED] spirv-val is not on PATH: install SPIRV-Tools (Ubuntu/Debian: sudo apt install spirv-tools) before packing shaders"
  echo "translator: $("$WRAP" --source-sha) (the tree expects $(cd "$ROOT/dm/gfx/tools" && "$ENV/venv/bin/python" -c 'from dmsh_chain import xlate_source_sha as s; print(s() if callable(s) else s)'))"
  echo "ready: $ENV"
}

# The translator library (lib) and SPIRV-Tools' shared library let the shader build run its Python half (each shader's SPIR-V rewrites, which hold the
# GIL) in DMSH_VK_PROCS sub-interpreters of its own process, one per core, as the phone's Prepare does: a sub-interpreter may not start programs, so with
# the translator and spirv-val as programs the build keeps one interpreter, and its threads share one core (docs/reference/packing.md, "The Linux
# packer's shader build runs on about one core"). The library is NativeAOT, from the phone's project (dm/gfx/tools/dmsh_xlate_android, Program.cs
# unchanged) with this machine's runtime identifier, in <env>/xlate/<source tree digest>/: vk_android_build.py checks the digest it embeds against
# the tree, so a new tree needs `lib` again (until then the packer uses the wrapper). The SDK stays in <env>/sdk; the NuGet packages are checked against
# linux/tools/xlate-nuget.sha512 before they are used
TREE=$(cd "$ROOT/dm/gfx/tools" && python3 xlate_tree.py 2>/dev/null) || TREE=
XLIB="$ENV/xlate/$TREE/libdmsh_xlate.so"
# (the AppImage carries the library of the tree it names, in the same layout: DM_XLATE_DIR; one built here comes first)
[ -f "$XLIB" ] || [ -z "$DM_XLATE_DIR" ] || [ -z "$TREE" ] || [ ! -f "$DM_XLATE_DIR/$TREE/libdmsh_xlate.so" ] || XLIB="$DM_XLATE_DIR/$TREE/libdmsh_xlate.so"
# SPIRV-Tools' shared library: SPIRV_VAL when it names one (a build of its own: Debian and Ubuntu package only the programs), else the system's
spirv_lib() { case "$SPIRV_VAL" in *.so|*.so.*) [ -f "$SPIRV_VAL" ] && { echo "$SPIRV_VAL"; return; } ;; esac; { ldconfig -p 2>/dev/null | awk '/libSPIRV-Tools-shared\.so /{print $NF; exit}'; ls /usr/lib64/libSPIRV-Tools-shared.so /usr/lib/libSPIRV-Tools-shared.so /usr/lib/*-linux-gnu/libSPIRV-Tools-shared.so 2>/dev/null; } | head -1; }
lib() {
  [ -n "$TREE" ] || { echo "[RED] dm/gfx/tools/xlate_tree.py gave no digest"; exit 1; }
  command -v clang >/dev/null || { echo "[RED] clang is not on PATH: the library is linked with it (Ubuntu/Debian: sudo apt install clang)"; exit 1; }
  a=$(rid); [ $a = arm64 ] && h=$DOTNET_SDK_ARM64_SHA512 || h=$DOTNET_SDK_X64_SHA512
  mkdir -p "$ENV"
  if [ ! -x "$ENV/sdk/dotnet" ] || ! "$ENV/sdk/dotnet" --list-sdks | grep -q "^$DOTNET_SDK_VERSION "; then
    fetch "https://builds.dotnet.microsoft.com/dotnet/Sdk/$DOTNET_SDK_VERSION/dotnet-sdk-$DOTNET_SDK_VERSION-linux-$a.tar.gz" "$ENV/sdk.tar.gz" 512 "$h"
    rm -rf "$ENV/sdk.part"; mkdir "$ENV/sdk.part"; tar -xzf "$ENV/sdk.tar.gz" -C "$ENV/sdk.part"; rm -f "$ENV/sdk.tar.gz"
    rm -rf "$ENV/sdk"; mv "$ENV/sdk.part" "$ENV/sdk"
  fi
  P="$ROOT/dm/gfx/tools/dmsh_xlate_android"; O="$ENV/xlate/$TREE"; N="$ENV/nuget.part"
  mkdir -p "$P/obj" && printf '%s\n' "$TREE" > "$P/obj/tree.sha"   # (embedded as the library's --tree-sha, as build.sh does)
  rm -rf "$O.part" "$N"
  # The NuGet packages (the NativeAOT compiler, the runtime packs, the project's own) are restored into an empty folder first, which runs none of them,
  # and each is checked against linux/tools/xlate-nuget.sha512 before anything is built from them
  dn() { DOTNET_ROOT="$ENV/sdk" NUGET_PACKAGES="$N" DOTNET_CLI_HOME="$ENV" DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 "$ENV/sdk/dotnet" "$@" \
    "$P/dmsh_xlate_android.csproj" -nologo -v quiet -r "linux-$a" -p:RuntimeIdentifier="linux-$a" -p:PublishAotUsingRuntimePack=false \
    -p:DisableUnsupportedError=false -p:NativeLib=Shared -p:OutputType=Library; }
  dn restore || { rm -rf "$N"; echo "[RED] the translator library's NuGet packages did not restore"; exit 1; }
  bad=$(find "$N" -name '*.nupkg.sha512' | while read -r f; do
    r=${f#"$N"/}; id=${r%%/*}; v=${r#*/}; v=${v%%/*}
    awk -F'\t' -v i="$id" -v v="$v" -v h="$(cat "$f")" '$1 == i && $2 == v && $3 == h {ok = 1} END {exit !ok}' "$ROOT/linux/tools/xlate-nuget.sha512" ||
      echo "$id $v"
  done)
  [ -z "$bad" ] || { rm -rf "$N"; echo "[RED] NuGet packages not in linux/tools/xlate-nuget.sha512 or with another sha512, nothing built:" $bad; exit 1; }
  dn publish --no-restore -c Release -o "$O.part" ||
    { rm -rf "$O.part" "$N"; echo "[RED] the translator library did not build: the packer goes on with the wrapper"; exit 1; }
  rm -rf "$N"
  mv "$O.part/dmsh_xlate.so" "$O.part/libdmsh_xlate.so"; rm -f "$O.part/dmsh_xlate.so.dbg"
  rm -rf "$O"; mv "$O.part" "$O"
  [ -n "$(spirv_lib)" ] || echo "[RED] SPIRV-Tools' libSPIRV-Tools-shared.so is not found: the packer keeps one core until it is (Fedora: spirv-tools-libs; Debian and Ubuntu package none: build SPIRV-Tools and name the library in SPIRV_VAL)"
  echo "translator library: $XLIB"
}

# Elden Ring's shader archives (shader/*.shaderbnd.dcx) are Kraken streams: shader_split.py's er_decode loads liber_dcx.so (DM_ER_DCX_LIB), built here once per
# source of dm/third_party/ooz (kraken.cpp + er_dcx.cpp) into <env>/er_dcx/<digest>/. Only a pack of Elden Ring needs it; without a C++ compiler the others pack as before
dcx() {
  O="$ROOT/dm/third_party/ooz"; CXX=${CXX:-$(command -v clang++ || command -v c++ || command -v g++)}
  h=$(cat "$O/kraken.cpp" "$O/er_dcx.cpp" "$O/stdafx.h" "$O/ooz_neon.h" | digest 256 | cut -c1-16); L="$ENV/er_dcx/$h/liber_dcx.so"
  if [ ! -f "$L" ]; then
    [ -n "$CXX" ] || { echo "[RED] no C++ compiler (clang++ or g++): Elden Ring's shader archives cannot be decoded" >&2; return 1; }
    mkdir -p "$(dirname "$L")"
    "$CXX" -shared -fPIC -O2 -g0 -fno-strict-aliasing -fwrapv -fno-strict-overflow -fvisibility=hidden -w -I"$O" "$O/kraken.cpp" "$O/er_dcx.cpp" -o "$L.part" &&
      mv "$L.part" "$L" || { echo "[RED] liber_dcx.so did not build" >&2; return 1; }
  fi
  echo "$L"
}

case "$1" in
  setup) setup ;;
  dcx) dcx ;;
  lib) lib ;;
  ""|-h|--help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//' ;;
  *) if ! venv_ok || [ ! -x "$WRAP" ]; then setup; fi   # (an if, not a || list: set -e must hold in setup)
     PATH="$ENV/venv/bin:$PATH"; export PATH   # (pack_android.py's shader steps look for python3.14 on PATH: this one, not a newer system Python)
     [ -n "$DM_ER_DCX_LIB" ] || { DM_ER_DCX_LIB=$(dcx) && export DM_ER_DCX_LIB || unset DM_ER_DCX_LIB; }
     SV=$(spirv_lib); [ -n "$SV" ] || [ ! -f "${DM_SPIRV_LIB:-/nonexistent}" ] || SV=$DM_SPIRV_LIB   # (DM_SPIRV_LIB: the AppImage's copy)
     if [ -n "$TREE" ] && [ -f "$XLIB" ] && [ -n "$SV" ]; then
       n=$(nproc 2>/dev/null || echo 4); [ "$n" -gt 12 ] && n=12   # (measured up to 12)
       echo "shader build: the translator and SPIRV-Tools libraries, ${DMSH_VK_PROCS:-$n} worker interpreters"
       DMSH_VK_PROCS=${DMSH_VK_PROCS:-$n} DMSH_VK_XLATE_J=${DMSH_VK_XLATE_J:-$n} XLATE="$XLIB" SPIRV_VAL="$SV" \
         exec "$ENV/venv/bin/python" "$ROOT/scripts/pack_android.py" "$@"
     fi
     echo "shader build: the translator program, on about one core for its Python half (linux/tools/linux-pack.sh lib: one per core)"
     DOTNET_ROOT="$ENV/dotnet" XLATE="$WRAP" exec "$ENV/venv/bin/python" "$ROOT/scripts/pack_android.py" "$@" ;;
esac
