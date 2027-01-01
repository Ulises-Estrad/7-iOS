#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

// A bundled replay is an input stream recorded with Cell's VMX rounding.
// Even tiny differences in steering accumulate over the course of a lap.
// Only the original header + stream pairs from this disc select that math.
// User recordings, ghosts and normal gameplay retain the host arithmetic.
namespace seven_replay {
struct ImportSignature {
    uint32_t headerBytes, inputBytes;
    uint64_t header, input;
};
inline constexpr ImportSignature recordings[]={
    {1843,10137,0x5a07e4c591362857ULL,0xc4645ddc95885f75ULL},
    {3516, 7748,0xc3ed895b2b761237ULL,0xb7d22ac752276b55ULL},
    {3578, 8733,0x13a9800214d659eaULL,0x6cb8bcdb522234e8ULL},
    {3569,10032,0x3031f37a54871af3ULL,0xc748a7250a680e51ULL},
    {3572, 7707,0x81f80ac8cd77d3d4ULL,0x0851d0a2d86b4078ULL},
    {3572, 7707,0x81f80ac8cd77d3d4ULL,0xcdec0d0f8ec50cb5ULL}, // Demo5 and Demo6 are identical
};
// Low byte is the disc stream ID. The visit number keeps two separate
// plays of the same course out of the same timing sample.
inline std::atomic<uint32_t> controller{0}, visit{0};
inline unsigned session() {
    return controller.load(std::memory_order_acquire) ? visit.load(std::memory_order_relaxed) : 0;
}
inline thread_local uint32_t candidates=0;
inline bool active() { return controller.load(std::memory_order_relaxed)!=0; }
inline void clear() { controller.store(0,std::memory_order_relaxed); }
inline unsigned match(uint32_t caller,uint32_t bytes,uint64_t hash) {
    if (caller==0x2e380) {
        clear();
        candidates=0;
        unsigned bit=1;
        for (auto& rec:recordings) {
            if (bytes==rec.headerBytes && hash==rec.header) candidates|=bit;
            bit<<=1;
        }
    } else if (caller==0x2e520) {
        unsigned allowed=candidates, id=0;
        candidates=0;
        for (auto& rec:recordings) {
            ++id;
            if ((allowed&1) && bytes==rec.inputBytes && hash==rec.input) return id;
            allowed>>=1;
        }
    }
    return 0;
}
template<class ReadByte>
inline unsigned identify(uint32_t caller,uint32_t bytes,ReadByte read) {
    if (caller!=0x2e380 && caller!=0x2e520) return 0;
    uint64_t h=14695981039346656037ULL;
    if (bytes<=10137)
        for (uint32_t i=0;i<bytes;++i) h=(h^uint8_t(read(i)))*1099511628211ULL;
    return match(caller,bytes,h);
}
// Do not enable the mode until the guest's channel-reset calls have returned.
struct Import {
    uint32_t target;
    unsigned demo=0;
    ~Import() {
        if (!target) return;
        auto serial=(visit.load(std::memory_order_relaxed)&~255u)+256u;
        visit.store(serial|(demo&255u),std::memory_order_relaxed);
        controller.store(target,std::memory_order_release);
    }
};
inline void reset_channel(uint32_t owner,uint32_t channel) {
    if (!channel && owner-12==controller.load(std::memory_order_relaxed)) clear();
}
inline void reset_input(uint32_t address,uint32_t mode) {
    if (mode!=1 && address && address==controller.load(std::memory_order_relaxed)) clear();
}
template<class ReadWord>
inline void update_scene(uint32_t scene,bool four,ReadWord read) {
    const auto current=controller.load(std::memory_order_relaxed);
    if (!current || read(scene+0x7c)==current || read(scene+0x80)==current) return;
    if (four && (read(scene+0x8c)==current || read(scene+0x90)==current)) return;
    clear();
}
inline void fused(float *d,const float *a,const float *b,const float *c,bool subtract) {
    for (int i=0;i<4;++i)
        d[i]=subtract ? -std::fma(a[i],c[i],-b[i]) : std::fma(a[i],c[i],b[i]);
}

// VMX estimate tables and interpolation from the Windows compatibility path.
// RPCS3 Common.h, GPL v2
// https://github.com/RPCS3/rpcs3/blob/0ebb63697666a54b44a4de69ef222c4ecee0001a/rpcs3/Emu/Cell/Common.h
using u32=uint32_t;
using s32=int32_t;
inline constexpr u32 ppu_vrefp_segments[32][2] =
{
	{0x7ff800, 0x3e1}, {0x783800, 0x3a7}, {0x70ea00, 0x371}, {0x6a0800, 0x340},
	{0x638800, 0x313}, {0x5d6200, 0x2ea}, {0x579000, 0x2c4}, {0x520800, 0x2a0},
	{0x4cc800, 0x27f}, {0x47ca00, 0x261}, {0x430800, 0x245}, {0x3e8000, 0x22a},
	{0x3a2c00, 0x212}, {0x360800, 0x1fb}, {0x321400, 0x1e5}, {0x2e4a00, 0x1d1},
	{0x2aa800, 0x1be}, {0x272c00, 0x1ac}, {0x23d600, 0x19b}, {0x209e00, 0x18b},
	{0x1d8800, 0x17c}, {0x1a9000, 0x16e}, {0x17ae00, 0x15b}, {0x14f800, 0x15b},
	{0x124400, 0x143}, {0x0fbe00, 0x143}, {0x0d3800, 0x12d}, {0x0ade00, 0x12d},
	{0x088400, 0x11a}, {0x065000, 0x11a}, {0x041c00, 0x108}, {0x020c00, 0x106},
};

inline constexpr u32 ppu_vrsqrtefp_segments[32][3] =
{
	{0x34fd00, 0x568, 0x00}, {0x2f9700, 0x4f3, 0x26}, {0x2aa500, 0x48d, 0xc8}, {0x261800, 0x435, 0xc8},
	{0x21e400, 0x3e7, 0x26}, {0x1dfe00, 0x3a2, 0x88}, {0x1a5c00, 0x365, 0xc8}, {0x16f800, 0x32e, 0x22},
	{0x13ca00, 0x2fc, 0x00}, {0x10ce00, 0x2d0, 0x00}, {0x0dfe00, 0x2a8, 0x00}, {0x0b5700, 0x283, 0x26},
	{0x08d400, 0x261, 0xc8}, {0x067300, 0x243, 0x26}, {0x043100, 0x226, 0x22}, {0x020b00, 0x20b, 0x26},
	{0x7ff400, 0x7a4, 0x00}, {0x785200, 0x700, 0x00}, {0x715400, 0x670, 0x00}, {0x6ae400, 0x5f2, 0x88},
	{0x64f200, 0x584, 0x00}, {0x5f6e00, 0x524, 0x00}, {0x5a4c00, 0x4cc, 0x00}, {0x558000, 0x47e, 0x22},
	{0x510200, 0x43a, 0x88}, {0x4cca00, 0x3fa, 0x88}, {0x48d000, 0x3c2, 0x88}, {0x450e00, 0x38e, 0x22},
	{0x418200, 0x35e, 0x22}, {0x3e2400, 0x332, 0x88}, {0x3af200, 0x30a, 0x88}, {0x37e800, 0x2e6, 0x22},
};

constexpr void ppu_vnormalize(s32& e, u32& m)
{
	const u32 shift = __builtin_clz(m) - 8;
	m = (m << shift) & 0x7fffff;
	e = 1 - static_cast<s32>(shift);
}

inline constexpr u32 ppu_vrefp(u32 x, bool nj)
{
	const u32 s = x & 0x80000000;
	s32 e = (x >> 23) & 0xff;
	u32 m = x & 0x7fffff;

	if (e == 0xff)
		return m ? x | 0x400000 : s;

	if (e == 0 && (nj || m == 0))
		return s | 0x7f800000;

	if (e == 0)
		ppu_vnormalize(e, m);

	const auto& seg = ppu_vrefp_segments[m >> 18];
	const u32 mant = seg[0] - seg[1] * ((m >> 9) & 0x1ff);
	const s32 exp = 253 - e;

	if (exp >= 0xff)
		return s | 0x7f800000;

	if (exp > 0)
		return s | exp << 23 | mant;

	if (nj)
		return s;

	const u32 full = mant | 0x800000, shift = 1 - exp, half = 1u << (shift - 1);
	const u32 rest = full & ((half << 1) - 1);
	return s | ((full >> shift) + (rest > half || (rest == half && (full >> shift) & 1)));
}

inline constexpr u32 ppu_vrsqrtefp(u32 x, bool nj)
{
	const u32 s = x & 0x80000000;
	s32 e = (x >> 23) & 0xff;
	u32 m = x & 0x7fffff;

	if (e == 0xff)
		return m ? x | 0x400000 : s ? 0x7fc00000 : 0;

	if (e == 0 && (nj || m == 0))
		return s | 0x7f800000;

	if (s)
		return 0x7fc00000;

	if (e == 0)
		ppu_vnormalize(e, m);

	const auto& seg = ppu_vrsqrtefp_segments[(e & 1) << 4 | m >> 19];
	const u32 key = (m >> 9) & 0x3ff;
	return (380 - e) >> 1 << 23 | (seg[0] - ((seg[1] * key) >> 2) - ((seg[2] >> (key & 7)) & 1));
}


inline float evaluate(float value, bool reciprocal, bool nj) {

    uint32_t bits; std::memcpy(&bits,&value,4);
    bits = reciprocal ? ppu_vrefp(bits,nj) : ppu_vrsqrtefp(bits,nj);
    std::memcpy(&value,&bits,4);
    return value;
}
} // namespace seven_replay
