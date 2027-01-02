#!/bin/bash
set -euo pipefail
mkdir -p build
cd build
fetch() {
  if [ ! -d "$1/.git" ]; then
    git init -q "$1"
    git -C "$1" fetch --depth=1 "$2" "$3"
    git -C "$1" checkout -q --detach FETCH_HEAD
  fi
  test "$(git -C "$1" rev-parse HEAD)" = "$3"
}
source ../ios/shaders.sh
if [ "${SEVEN_SHADERS_ONLY:-0}" = 1 ]; then exit 0; fi
xcrun --sdk iphoneos ibtool --compile LaunchScreen.storyboardc ../ios/LaunchScreen.storyboard \
    --minimum-deployment-target 16.0 --target-device iphone
test -s LaunchScreen.storyboardc/Info.plist
echo "PASS black launch storyboard"
fetch sdk https://github.com/sp00nznet/ps3recomp.git a679051ef304555291de2eb3ec8a3dbf64a761a8
fetch SDL https://github.com/libsdl-org/SDL.git 98d1f3a45aae568ccd6ed5fec179330f47d4d356
fetch FFmpeg https://github.com/FFmpeg/FFmpeg.git bf1b838f2ab88b4f8fd83443325c782ea0e0f7fa
if [ ! -f media/lib/libavcodec.a ]; then
  bash ../ios/media.sh
fi
clang -O2 -pthread ../ios/test_semaphore.c -o test_semaphore
./test_semaphore
clang -O2 ../ios/test_thread.c -o test_thread
./test_thread
clang -O2 -pthread ../ios/test_fifo.c -o test_fifo
./test_fifo
clang -O2 ../ios/test_flip.c -o test_flip
./test_flip
clang -O2 ../ios/test_pacing.c -o test_pacing
./test_pacing
clang -O2 ../ios/test_audio.c -o test_audio
./test_audio
clang++ -std=c++20 -O2 -I../windows/host ../ios/test_atrac_source.cpp -o test_atrac_source
./test_atrac_source test_atrac_source.tmp
clang -O2 -I../shared ../ios/test_scanout.c -o test_scanout
./test_scanout
clang -O2 -I../shared ../ios/test_page.c -o test_page
./test_page
clang -O2 ../ios/test_disc.c -o test_disc
./test_disc
clang++ -std=c++20 -O2 -ffp-contract=off ../ios/test_replay_math.cpp -o test_replay_math
./test_replay_math
clang -O2 -ffp-contract=off -Isdk/include -Isdk/runtime/spu ../ios/test_spu.c -o test_spu
./test_spu
clang++ -std=c++20 -O1 ../shared/test_graphics.cpp -o test_graphics
./test_graphics
python3 ../ios/prepare.py
clang -O2 -pthread -Isdk/include -Isdk/runtime/spu ../ios/test_mfc.c -o test_mfc
./test_mfc
python3 ../ios/check_metal.py
clang++ -std=c++20 -O2 -I. ../ios/test_exposure.cpp -o test_exposure
./test_exposure
clang++ -std=c++20 -O2 -I. -I../shared ../ios/test_lights.cpp -o test_lights
./test_lights
clang -O2 -Isdk/include -Isdk/libs/video ../ios/test_vertices.c sdk/libs/video/rsx_vertex_compact.c sdk/libs/video/rsx_dispatch.c -o test_vertices
./test_vertices
clang -O2 -Isdk/include -Isdk/libs/video ../ios/test_mesh.c sdk/libs/video/rsx_dispatch.c -o test_mesh
./test_mesh
clang -O2 ../ios/test_constants.c -o test_constants
./test_constants
clang -O2 -Isdk/include -Isdk/libs/video ../ios/test_fragment.c sdk/libs/video/rsx_fp_decompiler.c -o test_fragment
./test_fragment
clang -O2 -Isdk/include -Isdk/libs/video ../ios/test_packet.c sdk/libs/video/rsx_dispatch.c -o test_packet
./test_packet
clang -O2 -Isdk/include -Isdk/libs/video ../ios/test_planes.c sdk/libs/video/rsx_texture_layout.c -o test_planes
./test_planes
clang -O1 -Isdk/include -Isdk/runtime/syscalls -Isdk/runtime/platform -Isdk/runtime/ppu ../ios/test_memory.c -o test_memory
./test_memory
clang -O1 -Isdk/include -Isdk/libs/video ../ios/test_video.c -o test_video
./test_video
xcrun --sdk iphoneos clang -target arm64-apple-ios16.0 -isysroot "$(xcrun --sdk iphoneos --show-sdk-path)" -I. -fobjc-arc -fsyntax-only ../ios/Controller.m ../ios/Diagnostics.m
clang++ -std=c++20 -O2 -I. ../ios/test_guest_access.cpp -o test_guest_access
./test_guest_access
python3 ../ios/guest.py
clang -O2 -ffp-contract=off -fwrapv -I../ios -Isdk/include -Isdk/runtime/spu test_mixer_generated.c -o test_mixer
./test_mixer
clang -O2 -ffp-contract=off -fwrapv -I../ios -Isdk/include -Isdk/runtime/spu test_envelope_generated.c -o test_envelope
./test_envelope
clang -O2 -pthread -I../ios -Isdk/include -Isdk/runtime/spu ../ios/test_jobs.c -o test_jobs
./test_jobs
clang -O1 -Isdk/include -Isdk/libs/system -Isdk/runtime/ppu -Isdk/runtime/platform -c ../ios/test_storage.c -o test_storage.o
clang++ -std=c++20 -O1 -DSEVEN_TEST_STORAGE -Isdk/include -Isdk/runtime/ppu -Isdk/runtime/platform -Ippu ../shared/test_guest_menu.cpp test_storage.o -o test_guest_menu
./test_guest_menu
cmake -S ../ios -B device -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY
cmake --build device --target Seven -j 4 -- -k
mkdir -p Payload
cp -R device/Seven.app Payload/
app=Payload/Seven.app
cp -R LaunchScreen.storyboardc "$app/"
test -s "$app/LaunchScreen.storyboardc/Info.plist"
plutil -lint "$app/Info.plist"
python3 - "$app/Info.plist" <<'PY'
import plistlib, sys
sys.path.insert(0, '..')
from package import check_storage
with open(sys.argv[1], 'rb') as f:
    check_storage(plistlib.load(f))
print('PASS USB file sharing enabled and Files app integration disabled')
PY
xcrun lipo "$app/Seven" -verify_arch arm64
xcrun vtool -show-build "$app/Seven" | grep -Ei 'platform[[:space:]]+IOS'
nm "$app/Seven" | grep " _ppu_run$" > /dev/null
nm "$app/Seven" | grep ' _rsx_metal_backend_init$' > /dev/null
nm "$app/Seven" | grep ' _SevenPollPads$' > /dev/null
nm "$app/Seven" | grep ' _SevenGraphicsDraw$' > /dev/null
nm "$app/Seven" | grep ' _SevenMenuPad$' > /dev/null
nm "$app/Seven" | grep ' _SevenSaveResult$' > /dev/null
nm "$app/Seven" | grep ' _SevenWaitPut$' > /dev/null
nm "$app/Seven" | grep ' _SevenAudioStage$' > /dev/null
nm "$app/Seven" | grep ' _SevenMeshBind$' > /dev/null
nm "$app/Seven" | grep ' _SevenDecodePacket$' > /dev/null
nm "$app/Seven" | grep ' _g_spu_stop_service_hook$' > /dev/null
nm "$app/Seven" | grep ' _SevenIntro$' > /dev/null
test "$(plutil -extract CFBundleDisplayName raw "$app/Info.plist")" = 'Ridge Racer 7'
nm "$app/Seven" | grep ' _spvc_context_create$' > /dev/null
cp glslang/LICENSE.txt "$app/glslang-LICENSE.txt"
cp cross/LICENSE "$app/SPIRV-Cross-LICENSE.txt"
cp "$tools/LICENSE" "$app/SPIRV-Tools-LICENSE.txt"
cp "$tools/external/spirv-headers/LICENSE" "$app/SPIRV-Headers-LICENSE.txt"
cp sdk/LICENSE "$app/SDK-LICENSE.txt"
cp FFmpeg/COPYING.LGPLv2.1 "$app/FFmpeg-LICENSE.txt"
cp SDL/LICENSE.txt "$app/SDL-LICENSE.txt"
rm -f ../7-iOS-code.ipa
zip -qrX ../7-iOS-code.ipa Payload
cd ..
unzip -tq 7-iOS-code.ipa
unzip -Z1 7-iOS-code.ipa | grep -Fx 'Payload/Seven.app/Seven'
unzip -Z1 7-iOS-code.ipa | grep -Fx 'Payload/Seven.app/Info.plist'
shasum -a 256 7-iOS-code.ipa > ios.sha256



