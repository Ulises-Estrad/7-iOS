# Sourced by build.sh in build/. Keep host packages out of the iOS link.
fetch glslang https://github.com/KhronosGroup/glslang.git 1062752a891c95b2bfeed9e356562d88f9df84ac
fetch cross https://github.com/KhronosGroup/SPIRV-Cross.git 2c32b6bf86f3c4a5539aa1f0bacbd59fe61759cf
tools=glslang/External/spirv-tools
fetch "$tools" https://github.com/KhronosGroup/SPIRV-Tools.git 4d2f0b40bfe290dea6c6904dafdf7fd8328ba346
fetch "$tools/external/spirv-headers" https://github.com/KhronosGroup/SPIRV-Headers.git 3f17b2af6784bfa2c5aa5dbb8e0e74a607dd8b3b

if [ ! -f shaders/ready ]; then
    mkdir -p shaders
    flags=(-DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos
        -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY="$PWD/shaders" -DBUILD_SHARED_LIBS=OFF
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG")
    cmake -S glslang -B glslang-build "${flags[@]}" -DENABLE_PCH=OFF \
        -DGLSLANG_ENABLE_INSTALL=OFF -DGLSLANG_TESTS=OFF -DENABLE_GLSLANG_BINARIES=OFF \
        -DENABLE_HLSL=ON -DENABLE_OPT=ON -DSPIRV_WERROR=OFF -DSPIRV_SKIP_TESTS=ON \
        -DSPIRV_SKIP_EXECUTABLES=ON -DSKIP_SPIRV_TOOLS_INSTALL=ON
    cmake --build glslang-build --target glslang glslang-default-resource-limits -j 4
    cmake -S cross -B cross-build "${flags[@]}" -DSPIRV_CROSS_CLI=OFF \
        -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_ENABLE_HLSL=OFF \
        -DSPIRV_CROSS_ENABLE_CPP=OFF -DSPIRV_CROSS_ENABLE_REFLECT=OFF \
        -DSPIRV_CROSS_ENABLE_UTIL=OFF -DSPIRV_CROSS_ENABLE_MSL=ON
    cmake --build cross-build --target spirv-cross-c -j 4
    for lib in glslang glslang-default-resource-limits SPIRV-Tools-opt SPIRV-Tools spirv-cross-c spirv-cross-msl spirv-cross-glsl spirv-cross-core; do
        xcrun lipo "shaders/lib$lib.a" -verify_arch arm64
    done
    touch shaders/ready
fi
