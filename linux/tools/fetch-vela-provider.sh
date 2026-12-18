#!/usr/bin/env bash
# Vela's FSR 4 provider for Vulkan (https://github.com/zrprod9-cmyk/vela, folder provider/: dvj5411/fsr4vk with Vela's changes, among them the NPU path),
# made ready to build as a native library (linux/host/vela/awvela.cpp -> libawvela.so, CMake option NX_FSR4), as Vela's own aarch64 bench builds it
# (provider/build/build_bench_prv.sh: overlay/ov, overlay/ov2 and overlay/gen copied over fsr4vk):
#   dm/third_party/fsr4vk/src     the provider's sources        dm/third_party/fsr4vk/vkh  Vulkan-Headers v1.4.367 (the ones Vela pins)
#   dm/third_party/fsr4vk/assets  AMD's FSR 4.1.1 shaders and weights for outputs up to 1920x1080 (fsr411/general/1080; FSR 4.1.2 Lite reads none)
# Not committed (.gitignore): the AppImage build runs this script. Licences: provider GPL-3.0, AMD's shaders and weights MIT, zstd BSD, SR4 kernels
# GPL-2.0+ (Vela's LICENSING.md and THIRD_PARTY_NOTICES.md, copied next to the sources and into the AppImage). VELA_SRC=<a clone> skips the download.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
commit=980d1a5f359c19cbf636f17635bce09a2df3a7c0   # Vela 0.30.0, 2026-12-17 (dm/games/0400F5802371E000/VELA.md)
headers=v1.4.367
dest=dm/third_party/fsr4vk
if [ -f "$dest/COMMIT" ] && [ "$(cat "$dest/COMMIT")" = "$commit" ] && [ -d "$dest/assets/fsr411/general/1080" ]; then echo "Vela provider: already here ($commit)"; exit 0; fi
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
if [ -n "${VELA_SRC:-}" ]; then git -C "$VELA_SRC" cat-file -e "$commit^{commit}"; git -c advice.detachedHead=false clone -q --no-checkout "$VELA_SRC" "$tmp/vela"
else git -c advice.detachedHead=false clone -q --filter=blob:none --no-checkout https://github.com/zrprod9-cmyk/vela.git "$tmp/vela"; fi
git -C "$tmp/vela" sparse-checkout set --no-cone /provider/ /LICENSING.md /THIRD_PARTY_NOTICES.md /plugin/assets/licenses/fsr4vk/
git -C "$tmp/vela" checkout -q "$commit"
git -c advice.detachedHead=false clone -q --depth 1 --branch "$headers" https://github.com/KhronosGroup/Vulkan-Headers.git "$tmp/vkh"
p=$tmp/vela/provider
rm -rf "$dest"; mkdir -p "$dest/assets/fsr411/general" "$dest/licenses"
cp -r "$p/fsr4vk" "$dest/src"
cp "$p"/overlay/ov/* "$dest/src/native/"
cp "$p"/overlay/ov2/*.h "$p"/overlay/ov2/*.hpp "$dest/src/native/"
cp "$p"/overlay/gen/*.hpp "$dest/src/native/"
cp "$p/overlay/ov2/provider/ffx_vk_provider.cpp" "$dest/src/provider/ffx_vk_provider.cpp"
cp -r "$tmp/vkh/include" "$dest/vkh"
cp -r "$p/vela_assets/fsr411/general/1080" "$dest/assets/fsr411/general/"
cp "$tmp/vela/LICENSING.md" "$tmp/vela/THIRD_PARTY_NOTICES.md" "$dest/licenses/"
cp "$tmp"/vela/plugin/assets/licenses/fsr4vk/* "$dest/licenses/" 2>/dev/null || true
cp "$p/fsr4vk/LICENSES/GPL-3.0.txt" "$dest/licenses/"
cp "$p/README.md" "$dest/PROVIDER-README.md"
git -C "$tmp/vela" rev-parse HEAD > "$dest/COMMIT.full"; echo "$commit" > "$dest/COMMIT"
echo "Vela provider in $dest ($(du -sh "$dest" | cut -f1))"
