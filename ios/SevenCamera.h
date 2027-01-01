#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <atomic>

// The scene's visibility tests read the vertical lens before Metal widens
// the world for the output. Keep them conservative on both sides of the
// original camera. The projection builder must still receive the exact
// recorded angle: the rasterizer already applies the output aspect once.
namespace seven_camera {
inline uint32_t bits(float f) {
    uint32_t n;
    std::memcpy(&n,&f,4);
    return n;
}
inline float value(uint32_t n) {
    float f;
    std::memcpy(&f,&n,4);
    return f;
}
inline float visibility_extent(unsigned gw,unsigned gh,unsigned w,unsigned h) {
    if (!((gw==1920 && gh==1080) || (gw==1280 && gh==720))) return 1.f;
    if (!w || !h || w*9u==h*16u) return 1.f;
    const float ratio=(9.f*w)/(16.f*h);
    // Leave a little room for the width of a car and a frame of motion.
    return 1.08f * (ratio>1.f ? ratio : 1.f/ratio);
}
struct Lens {
    std::atomic<uint32_t> camera{0};
    std::atomic<uint64_t> angles{0};

    uint32_t visibility(uint32_t target,uint32_t original,float extent) {
        const float fov=value(original);
        if (!target || !(extent>1.f && extent<2.f) || !(fov>0.f && fov<3.f)) {
            if (target==camera.load(std::memory_order_relaxed))
                camera.store(0,std::memory_order_release);
            return original;
        }
        const auto wide=bits(2.f*std::atan(extent*std::tan(.5f*fov)));
        angles.store((uint64_t(original)<<32)|wide,std::memory_order_relaxed);
        camera.store(target,std::memory_order_release);
        return wide;
    }
    uint32_t projection(uint32_t target,uint32_t stored) const {
        if (!target || target!=camera.load(std::memory_order_acquire)) return stored;
        const uint64_t pair=angles.load(std::memory_order_relaxed);
        return uint32_t(pair)==stored ? uint32_t(pair>>32) : stored;
    }
};
inline Lens lens;
}
