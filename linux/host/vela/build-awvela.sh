#!/bin/sh
# libawvela.so: Vela's FSR 4 provider (dm/third_party/fsr4vk, linux/tools/fetch-vela-provider.sh) as one native library, as Vela's aarch64 bench builds it.
# build-awvela.sh <output .so>. Exit 1 when the provider has not been fetched. Vela pins Vulkan-Headers v1.4.367: they come before any other
set -eu
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); V="$ROOT/dm/third_party/fsr4vk"
[ -f "$V/src/provider/ffx_vk_provider.cpp" ] || { echo "build-awvela: no $V (linux/tools/fetch-vela-provider.sh)"; exit 1; }
mkdir -p "$(dirname "$1")"
${CXX:-clang++} -std=c++20 -shared -fPIC -O2 -g0 -w -fvisibility=hidden -fvisibility-inlines-hidden -Wl,--no-undefined \
  -I"$V/vkh" -I"$V/src" -I"$V/src/native" -I"$V/src/amd-fidelityfx-sdk/Kits/FidelityFX/api/include" \
  "$ROOT/linux/host/vela/awvela.cpp" -l:libvulkan.so.1 -ldl -lpthread -o "$1"
