cmake_minimum_required(VERSION 3.20)
project(Seven LANGUAGES C CXX OBJC)
set(CMAKE_CXX_STANDARD 20)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDK "${CMAKE_CURRENT_SOURCE_DIR}/../build/sdk")
set(GUEST "${CMAKE_CURRENT_SOURCE_DIR}/../build")
add_subdirectory(../build/SDL sdl EXCLUDE_FROM_ALL)
add_subdirectory("${SDK}" runtime EXCLUDE_FROM_ALL)
target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_HAVE_MSL_TRANSLATION=1 ENABLE_HLSL=1)
target_include_directories(ps3recomp_runtime PRIVATE "${GUEST}/glslang" "${GUEST}/cross")
file(GLOB PPU "${GUEST}/ppu/*.cpp")
file(GLOB SPU "${GUEST}/spu/*/spu_recomp.c" "${GUEST}/spu/*.c")
add_executable(Seven MACOSX_BUNDLE ../shared/NetDisc.cpp ../shared/Intro.cpp ../shared/Graphics.cpp Graphics.m main.m Diagnostics.m Controller.m
    "${GUEST}/boot.cpp" "${GUEST}/ppu_hle_nids.cpp"
    "${GUEST}/font_overrides.cpp" "${GUEST}/dmux_overrides.cpp"
    ../windows/host/stubs.cpp ../windows/host/hle_overrides.cpp
    ../windows/host/pamf_overrides.cpp
    "${SDK}/runtime/ppu/ppu_loader.cpp" "${SDK}/runtime/ppu/ppu_fs.cpp"
    "${SDK}/runtime/ppu/ppu_hle.cpp" "${SDK}/runtime/ppu/ppu_sysprx.cpp"
    "${SDK}/runtime/spu/spu_dispatch_mt.c"
    ${SPU} ${PPU})
set_target_properties(Seven PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist" LINKER_LANGUAGE CXX)
set_source_files_properties(Graphics.m main.m Diagnostics.m Controller.m PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
set_source_files_properties(${PPU} PROPERTIES COMPILE_OPTIONS "-O2;-w")
set_source_files_properties(${SPU} "${SDK}/runtime/spu/spu_dispatch_mt.c" PROPERTIES COMPILE_DEFINITIONS SPU_USE_DISPATCH_MT COMPILE_OPTIONS "-O2;-w")
target_compile_options(Seven PRIVATE -ffp-contract=off)
target_include_directories(Seven PRIVATE "." "../shared" "${GUEST}/ppu" "${SDK}/include" "${GUEST}" "${SDK}/libs/video"
    "${SDK}/runtime/ppu" "${SDK}/runtime/spu" "${SDK}/runtime/memory"
    "${SDK}/runtime/syscalls" "${SDK}/runtime/platform")
target_link_libraries(Seven PRIVATE SDL2::SDL2 ps3recomp_runtime "-framework GameController" "-framework UIKit" "-framework AVFoundation" "-framework Metal" "-framework QuartzCore")
foreach(lib glslang glslang-default-resource-limits SPIRV-Tools-opt SPIRV-Tools
            spirv-cross-c spirv-cross-msl spirv-cross-glsl spirv-cross-core)
    target_link_libraries(Seven PRIVATE "${GUEST}/shaders/lib${lib}.a")
endforeach()
target_sources(Seven PRIVATE "${GUEST}/adec_overrides.cpp" "${GUEST}/vdec_overrides.cpp" "${GUEST}/atrac_overrides.cpp")
target_include_directories(Seven PRIVATE "${GUEST}/media/include")
target_link_libraries(Seven PRIVATE "${GUEST}/media/lib/libavcodec.a" "${GUEST}/media/lib/libswscale.a" "${GUEST}/media/lib/libavutil.a")
