#include <cstdint>
#include <cstring>

extern "C" {
extern uint8_t *vm_base;
extern uint32_t ppu_vm_size;
void SevenLog(const char *, ...);
}

// CommonStartUp children create their sprite at frame zero. Run only the
// original stop + parent callback on frame one, before the fade-in starts.
// Leave the rating, save prompts, minigame and title sequences alone.
extern "C" void SevenIntro(unsigned address) {
    if (address < 0x10000 || uint64_t(address) + 60852 > ppu_vm_size) return;
    auto *data = vm_base + address;
    if (memcmp(data, "SWG\0", 4) || memcmp(data + 8, "CommonStartUp", 14)) return;
    auto read = [data](unsigned offset) {
        uint32_t n;
        memcpy(&n, data + offset, 4);
        return __builtin_bswap32(n);
    };
    struct Child { unsigned table, second, callback; };
    constexpr Child logos[] = {
        {0x6800, 0x6300, 0x1ec}, {0x74ac, 0x6fac, 0x258}, {0x817c, 0x7c58, 0x2c4}
    };
    for (auto logo : logos) {
        if (read(logo.table + 8) != logo.second || read(logo.table + 12) != 1 ||
            read(logo.table - 4) != ((logo.callback << 2) | 6u)) {
            SevenLog("unknown startup timeline, keeping original");
            return;
        }
    }
    for (auto logo : logos) {
        uint32_t command = __builtin_bswap32(logo.table - 4);
        memcpy(data + logo.table + 8, &command, 4);
    }
    SevenLog("shortened three startup logo timelines");
}
