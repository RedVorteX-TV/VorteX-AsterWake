#!/bin/sh
# Builds FFmpeg's libavcodec for aarch64 Linux from its release archive (FFMPEG_VER, checked against FFMPEG_SHA256) in the cross image, with one thing in it: the
# H.264 decoder the host's movie decoder uses where the system has none of its own (dm/host/plat/movie_avc_ffmpeg.c). Static, LGPL-2.1-or-later as configured
# (no --enable-gpl, no --enable-nonfree), no assembler needed beside the compiler's. linux/build.sh runs it when its output is missing.
# Output: linux/build/ffmpeg/out/{include/libavcodec,include/libavutil,lib/libavcodec.a,lib/libavutil.a}
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd); VER=${FFMPEG_VER:-8.1.4}; SHA=${FFMPEG_SHA256:-8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac}; . "$ROOT/linux/common.sh"
D="$ROOT/linux/build/ffmpeg"; A="$D/ffmpeg-$VER.tar.xz"; mkdir -p "$D"
[ -f "$A" ] || { curl -fsSL -o "$A.part" "https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz" && mv "$A.part" "$A"; }
echo "$SHA  $A" | sha256sum -c - >/dev/null || { echo "[RED] $A: not the pinned sha256, nothing built"; exit 1; }
nx_run "cd linux/build/ffmpeg && { [ -f src/configure ] || { mkdir -p src && tar -xJf ffmpeg-$VER.tar.xz -C src --strip-components=1; }; } && mkdir -p b && cd b && \
  ../src/configure --prefix=/src/linux/build/ffmpeg/out --enable-cross-compile --arch=aarch64 --target-os=linux --cc='clang --target=aarch64-linux-gnu' --host-cc=clang \
    --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip --enable-pic --enable-static --disable-shared --disable-autodetect --disable-everything \
    --disable-programs --disable-doc --disable-avdevice --disable-avformat --disable-avfilter --disable-swscale --disable-swresample --disable-network \
    --disable-debug --enable-decoder=h264 --enable-parser=h264 >/dev/null && make -j\$(nproc) >/dev/null && make install >/dev/null"
ls "$ROOT/linux/build/ffmpeg/out/lib/"libav*.a
