#!/bin/bash
set -euo pipefail
cd FFmpeg
prefix="$PWD/../media"
sdk=$(xcrun --sdk iphoneos --show-sdk-path)
target=arm64-apple-ios16.0
./configure --prefix="$prefix" --target-os=darwin --arch=arm64 --enable-cross-compile \
    --sysroot="$sdk" --cc="$(xcrun --sdk iphoneos -f clang)" \
    --extra-cflags="-target $target" --extra-ldflags="-target $target" \
    --disable-programs --disable-doc --disable-debug --disable-network --disable-autodetect \
    --disable-everything --disable-avdevice --disable-avformat --disable-avfilter \
    --disable-swresample --disable-asm --disable-shared --enable-static --enable-pic \
    --enable-avcodec --enable-avutil --enable-swscale --enable-decoder=mpeg2video,atrac3p \
    --enable-parser=mpegvideo
make -j4 install
