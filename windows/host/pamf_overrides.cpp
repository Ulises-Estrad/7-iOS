/* Ridge Racer 7's ten imported PAMF queries, implemented against guest EAs.
 * Format/ABI reference: RPCS3 db7d845e09020d37ed53d2043d9e438c806e8ea4,
 * rpcs3/Emu/Cell/Modules/cellPamf.{h,cpp}:
 * https://github.com/RPCS3/rpcs3/blob/db7d845e09020d37ed53d2043d9e438c806e8ea4/rpcs3/Emu/Cell/Modules/cellPamf.cpp
 * This is metadata parsing; it does not provide a movie/audio decoder.
 * Reader state uses the real 128-byte guest ABI, never host pointers.
 */
#include "ppu_recomp.h"
#include <cstdint>
#include <cstring>

extern "C" {
extern uint8_t* vm_base;
void ps3_hle_register_ctx(uint32_t, const char*, void (*)(ppu_context*));
}

namespace {
constexpr uint32_t stream_not_found = 0x80610501u;
constexpr uint32_t invalid_pamf = 0x80610502u;
constexpr uint32_t invalid_arg = 0x80610503u;
constexpr uint32_t unknown_type = 0x80610504u;
constexpr uint32_t unsupported_version = 0x80610505u;
constexpr uint32_t unknown_stream = 0x80610506u;
constexpr uint32_t verify_on = 1, minimum_header = 2;
constexpr uint32_t sequence_offset = 0x50, period_offset = 0x70;
constexpr uint32_t group_offset = 0x82, streams_offset = 0x88;
constexpr uint32_t stream_stride = 48, reader_size = 128;
constexpr uint64_t address_limit = UINT64_C(0x100000000);

bool range(uint64_t ea, uint64_t length) {
    return vm_base && ea != 0 && ea < address_limit && length <= address_limit - ea;
}
uint32_t arg(ppu_context* c, unsigned n) { return static_cast<uint32_t>(c->gpr[n]); }
void result(ppu_context* c, uint32_t v) {
    c->gpr[3] = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v)));
}
uint64_t pts(uint32_t ea) {
    return (uint64_t(vm_read16(ea)) << 32) | vm_read32(ea + 2);
}

struct Sizes { uint64_t header, data; uint16_t version; };
uint32_t sizes(uint32_t ea, uint64_t file_size, Sizes& s) {
    if (!range(ea, 16)) return invalid_arg;
    if (vm_read32(ea) != 0x50414d46u) return unknown_type; // PAMF
    const uint32_t v = vm_read32(ea + 4);
    if (v == 0x30303430u) s.version = 40;
    else if (v == 0x30303431u) s.version = 41;
    else return unsupported_version;
    s.header = uint64_t(vm_read32(ea + 8)) * 2048;
    s.data = uint64_t(vm_read32(ea + 12)) * 2048;
    return !s.header || (file_size && s.header + s.data != file_size) ? invalid_pamf : 0;
}

// The first six are PAMF coding types. Unknown coding types are not guessed.
uint32_t stream_type(uint32_t stream, uint8_t& type, uint8_t& channel) {
    if (!range(stream, stream_stride)) return invalid_pamf;
    const uint8_t coding = vm_read8(stream);
    switch (coding) {
    case 0x1b: type = 0; break;
    case 0x02: type = 1; break;
    case 0xdc: type = 2; break;
    case 0x80: type = 3; break;
    case 0x81: type = 4; break;
    case 0xdd: type = 5; break;
    default: return stream_not_found;
    }
    channel = vm_read8(stream + (type < 2 ? 4 : 5)) & 15;
    return 0;
}
bool same_type(uint8_t type, uint8_t requested) {
    if (requested == 20) return type == 0 || type == 1;
    if (requested == 21) return type >= 2 && type <= 4;
    if (requested == 22) return type == 3 || type == 7;
    return type == requested;
}

// VERIFY_ON checks the sequence, group, channel uniqueness and EP tables.
// Arithmetic is widened before bounds checks; malformed guest pointers return
// an error instead of reproducing firmware pointer faults/overflow bugs.
uint32_t verify(uint32_t ea, const Sizes& s, uint32_t attributes) {
    if (!range(ea, streams_offset)) return invalid_arg;
    const uint32_t marks = vm_read32(ea + 16), marks_size = vm_read32(ea + 20);
    const uint32_t extra = vm_read32(ea + 24), extra_size = vm_read32(ea + 28);
    auto section_ok = [&](uint32_t off, uint32_t len) {
        return (!off && !len) || (off && len && uint64_t(off) + len <= s.header);
    };
    if (!section_ok(marks, marks_size) || !section_ok(extra, extra_size) ||
        uint64_t(extra) < uint64_t(marks) + marks_size) return invalid_pamf;
    const uint64_t seq_size = vm_read32(ea + sequence_offset);
    const uint64_t period_size = vm_read32(ea + period_offset);
    const uint64_t group_size = vm_read32(ea + group_offset);
    if (sequence_offset + 4 + seq_size > s.header ||
        period_offset + 4 + period_size > s.header ||
        group_offset + 4 + group_size > s.header ||
        period_size < 18 || seq_size < 32 ||
        group_size + 4 > period_size - 18 + 4 ||
        period_size + 4 > seq_size - 32 + 4) return invalid_pamf;
    const uint64_t start = pts(ea + 0x56), end = pts(ea + 0x5c);
    const uint64_t period_start = pts(ea + 0x74);
    // Firmware uses the period's start high word for the end timestamp too.
    const uint64_t period_end = (uint64_t(vm_read16(ea + 0x74)) << 32) | vm_read32(ea + 0x7c);
    if (end > UINT32_MAX || start >= end || period_end > UINT32_MAX ||
        period_start >= period_end || period_start != start ||
        vm_read8(ea + 0x6f) != 1 || vm_read8(ea + 0x81) != 1) return invalid_pamf;
    const unsigned count = vm_read8(ea + 0x87);
    const uint64_t stream_end = streams_offset + uint64_t(count) * stream_stride;
    if (!count || vm_read32(ea + 0x6a) != count ||
        stream_end > group_offset + 4 + group_size ||
        !range(ea, stream_end)) return invalid_pamf;
    uint16_t channels[6]{};
    uint64_t first_ep = 0, next_ep = 0;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t stream = ea + streams_offset + i * stream_stride;
        uint8_t type = 0, ch = 0;
        if (stream_type(stream, type, ch)) return unknown_stream;
        const uint16_t bit = uint16_t(1u << ch);
        if (channels[type] & bit) return invalid_pamf;
        channels[type] |= bit;
        const uint32_t ep_off = vm_read32(stream + 8), ep_count = vm_read32(stream + 12);
        const uint64_t ep_bytes = uint64_t(ep_count) * 12;
        if ((!ep_count && ep_off) || (ep_count && (!ep_off || uint64_t(ep_off) + ep_bytes > s.header)))
            return invalid_pamf;
        if (!ep_off || (attributes & minimum_header)) continue;
        if (!range(uint64_t(ea) + ep_off, ep_bytes)) return invalid_pamf;
        if (!first_ep) first_ep = next_ep = ep_off;
        if (next_ep != ep_off) return invalid_pamf;
        uint64_t previous_rpn = 0;
        for (uint32_t n = 0; n < ep_count; ++n) {
            const uint32_t ep = ea + ep_off + n * 12;
            const uint64_t ep_pts = pts(ep + 2);
            const uint64_t rpn = uint64_t(vm_read32(ep + 8)) * 2048;
            if (ep_pts > UINT32_MAX || rpn > s.data || rpn < previous_rpn) return invalid_pamf;
            previous_rpn = rpn;
        }
        next_ep += ep_bytes;
    }
    uint64_t content_end = first_ep ? first_ep : (marks ? marks : extra);
    if (content_end && period_offset + 4 + period_size != content_end) return invalid_pamf;
    if (next_ep && !marks) {
        if (extra && extra != next_ep) return invalid_pamf;
    } else if (next_ep && marks != next_ep) {
        return invalid_pamf;
    } else if (marks && !(attributes & minimum_header)) {
        if (!range(uint64_t(ea) + marks, 8)) return invalid_pamf;
        const uint64_t size = vm_read32(ea + marks);
        const uint64_t count_marks = vm_read16(ea + marks + 6); // Firmware's offset.
        if (size + 4 != marks_size || 2 + count_marks * 0x28 != size) return invalid_pamf;
    }
    return 0;
}

struct Reader { uint32_t header, sequence, group, current; unsigned count; };
uint32_t reader(uint32_t ea, Reader& r, bool need_current) {
    if (!range(ea, reader_size)) return invalid_arg;
    if (vm_read16(ea + 20) != 0) return unknown_type; // This title imports PAMF, not PSMF.
    r.header = vm_read32(ea + 36);
    r.sequence = vm_read32(ea + 40);
    r.group = vm_read32(ea + 48);
    r.current = vm_read32(ea + 52);
    if (!range(r.header, 16) || !range(r.sequence, 32) || !range(r.group, 6)) return invalid_pamf;
    r.count = vm_read8(r.group + 5);
    if (!range(r.group, 6 + uint64_t(r.count) * stream_stride)) return invalid_pamf;
    if (need_current) {
        const uint32_t index = vm_read32(ea + 32);
        if (index >= r.count || r.current != r.group + 6 + index * stream_stride) return invalid_pamf;
    }
    return 0;
}

void get_offset_size(ppu_context* c) {
    const uint32_t ea = arg(c, 3), out_off = arg(c, 5), out_size = arg(c, 6);
    if ((out_off && !range(out_off, 8)) || (out_size && !range(out_size, 8))) {
        result(c, invalid_arg); return;
    }
    Sizes s{}; const uint32_t ret = sizes(ea, c->gpr[4], s);
    if (!ret) {
        if (out_off) vm_write64(out_off, s.header);
        if (out_size) vm_write64(out_size, s.data);
    }
    result(c, ret);
}
void get_header_size(ppu_context* c) {
    const uint32_t out = arg(c, 5);
    if (out && !range(out, 8)) { result(c, invalid_arg); return; }
    Sizes s{}; const uint32_t ret = sizes(arg(c, 3), c->gpr[4], s);
    if (!ret && out) vm_write64(out, s.header);
    result(c, ret);
}
void initialize(ppu_context* c) {
    const uint32_t self = arg(c, 3), header = arg(c, 4), attributes = arg(c, 6);
    if (!range(self, reader_size)) { result(c, invalid_arg); return; }
    std::memset(vm_base + self, 0, reader_size);
    vm_write32(self + 16, attributes);
    Sizes s{}; uint32_t ret = sizes(header, c->gpr[5], s);
    if (ret) { result(c, ret); return; }
    if (!range(header, streams_offset)) { result(c, invalid_arg); return; }
    if (attributes & verify_on) {
        vm_write16(self + 22, s.version);
        vm_write64(self, s.header); vm_write64(self + 8, s.data);
        ret = verify(header, s, attributes);
        if (ret) { result(c, ret); return; }
    }
    vm_write32(self + 36, header);
    vm_write32(self + 40, header + sequence_offset);
    vm_write32(self + 24, UINT32_MAX);
    vm_write32(self + 28, UINT32_MAX);
    vm_write32(self + 32, UINT32_MAX);
    if (!vm_read8(header + 0x6f)) { result(c, invalid_pamf); return; }
    vm_write32(self + 24, 0); vm_write32(self + 44, header + period_offset);
    if (vm_read8(header + 0x81)) {
        const unsigned count = vm_read8(header + 0x87);
        if (!range(header, streams_offset + uint64_t(count) * stream_stride) ||
            streams_offset + uint64_t(count) * stream_stride > s.header) {
            result(c, invalid_pamf); return;
        }
        vm_write32(self + 28, 0); vm_write32(self + 48, header + group_offset);
        if (count) {
            vm_write32(self + 32, 0); vm_write32(self + 52, header + streams_offset);
        }
    }
    result(c, 0);
}

void presentation(ppu_context* c, bool end) {
    const uint32_t out = arg(c, 4); Reader r{};
    uint32_t ret = reader(arg(c, 3), r, false);
    if (!ret && !range(out, 8)) ret = invalid_arg;
    if (!ret) {
        const uint32_t source = r.sequence + (end ? 12 : 6);
        vm_write32(out, vm_read16(source)); vm_write32(out + 4, vm_read32(source + 2));
    }
    result(c, ret);
}
void start_time(ppu_context* c) { presentation(c, false); }
void end_time(ppu_context* c) { presentation(c, true); }
void number_specific(ppu_context* c) {
    Reader r{}; const uint32_t ret = reader(arg(c, 3), r, false);
    if (ret) { result(c, ret); return; }
    const uint8_t requested = uint8_t(arg(c, 4)); unsigned found = 0;
    for (unsigned i = 0; i < r.count; ++i) {
        uint8_t type = 0, ch = 0;
        if (!stream_type(r.group + 6 + i * stream_stride, type, ch) && same_type(type, requested)) ++found;
    }
    c->gpr[3] = found;
}
void set_type_index(ppu_context* c) {
    const uint32_t self = arg(c, 3); Reader r{}; uint32_t ret = reader(self, r, false);
    if (ret) { result(c, ret); return; }
    const uint8_t requested = uint8_t(arg(c, 4)), ordinal = uint8_t(arg(c, 5));
    if (ordinal >= r.count) { result(c, invalid_arg); return; }
    unsigned found = 0;
    for (unsigned i = 0; i < r.count; ++i) {
        uint8_t type = 0, ch = 0; const uint32_t stream = r.group + 6 + i * stream_stride;
        if (stream_type(stream, type, ch) || !same_type(type, requested)) continue;
        if (found++ == ordinal) {
            vm_write32(self + 32, i); vm_write32(self + 52, stream);
            c->gpr[3] = i; return; // Returns the overall stream index, not CELL_OK.
        }
    }
    result(c, stream_not_found);
}
void get_type_channel(ppu_context* c) {
    Reader r{}; uint32_t ret = reader(arg(c, 3), r, true);
    const uint32_t out_type = arg(c, 4), out_ch = arg(c, 5);
    if (!ret && ((out_type && !range(out_type, 1)) || (out_ch && !range(out_ch, 1)))) ret = invalid_arg;
    uint8_t type = 0, ch = 0;
    if (!ret) ret = stream_type(r.current, type, ch);
    if (!ret) {
        if (out_type) vm_write8(out_type, type);
        if (out_ch) vm_write8(out_ch, ch);
    }
    result(c, ret);
}
void type_to_filter(ppu_context* c) {
    const uint8_t type = uint8_t(arg(c, 3)), ch = uint8_t(arg(c, 4));
    const uint32_t out = arg(c, 5);
    if (!range(out, 16) || ch >= 16 || type > 9) { result(c, invalid_arg); return; }
    const bool video = type == 0 || type == 1 || type == 6;
    uint8_t minor = 0;
    switch (type) {
    case 2: case 7: minor = ch; break;
    case 3: minor = uint8_t(0x40 | ch); break;
    case 4: minor = uint8_t(0x30 | ch); break;
    case 5: case 9: minor = uint8_t(0x20 | ch); break;
    case 8: minor = uint8_t(0x10 | ch); break;
    default: break;
    }
    vm_write32(out, video ? 0xe0 | ch : 0xbd);
    vm_write32(out + 4, minor);
    vm_write32(out + 8, type == 0 ? 1 : 0);
    vm_write32(out + 12, 0);
    result(c, 0);
}

void get_info(ppu_context* c) {
    Reader r{}; uint32_t ret = reader(arg(c, 3), r, true);
    uint8_t type = 0, ch = 0;
    if (!ret && stream_type(r.current, type, ch)) ret = invalid_pamf;
    const uint32_t out = arg(c, 4), capacity = arg(c, 5);
    const uint32_t needed = type == 0 ? 32 : (type == 1 ? 24 : 8);
    if (!ret && (type == 5 || capacity < needed || !range(out, needed))) ret = invalid_arg;
    if (ret) { result(c, ret); return; }
    const uint32_t data = r.current + 16;
    if (type < 2) {
        const uint8_t flags = vm_read8(data + 2), aspect = vm_read8(data + 3);
        const uint8_t signal = (flags >> 6) & 1;
        const uint32_t sar = out + 6;
        vm_write16(sar, aspect == 0xff ? vm_read16(data + 4) : 0);
        vm_write16(sar + 2, aspect == 0xff ? vm_read16(data + 6) : 0);
        vm_write16(out + 10, uint16_t(vm_read8(data + 9) * 16));
        vm_write16(out + 12, uint16_t(vm_read8(data + 11) * 16));
        const uint32_t signal_out = out + (type == 0 ? 22 : 18);
        vm_write8(signal_out, signal ? vm_read8(data + 20) >> 5 : 0);
        vm_write8(signal_out + 1, signal ? (vm_read8(data + 20) >> 4) & 1 : 0);
        for (unsigned n = 0; n < 3; ++n) vm_write8(signal_out + 2 + n, signal ? vm_read8(data + 21 + n) : 0);
        if (type == 0) {
            vm_write8(out, vm_read8(data)); vm_write8(out + 1, vm_read8(data + 1));
            vm_write8(out + 2, flags >> 7); vm_write8(out + 3, signal);
            vm_write8(out + 4, uint8_t((flags & 15) - 1)); vm_write8(out + 5, aspect);
            for (unsigned n = 0; n < 4; ++n) vm_write16(out + 14 + n * 2, vm_read16(data + 12 + n * 2));
            const uint8_t coding_flags = vm_read8(data + 24);
            vm_write8(out + 27, coding_flags >> 7);
            vm_write8(out + 28, (coding_flags >> 6) & 1);
            vm_write8(out + 29, (coding_flags >> 4) & 3);
            vm_write8(out + 30, coding_flags & 3);
            vm_write8(out + 31, vm_read8(data + 25));
        } else {
            const uint8_t profile = vm_read8(data);
            vm_write8(out, profile == 0x44 ? 3 : (profile == 0x48 ? 1 : 255));
            vm_write8(out + 1, flags >> 7); vm_write8(out + 2, signal);
            vm_write8(out + 3, flags & 15); vm_write8(out + 4, aspect);
            vm_write16(out + 14, vm_read16(data + 12)); vm_write16(out + 16, vm_read16(data + 14));
        }
    } else {
        vm_write32(out, vm_read8(data + 3) & 15); // SDK enum, not Hz.
        vm_write8(out + 4, vm_read8(data + 2) & 15);
        if (type == 3) vm_write16(out + 6, vm_read8(data + 4) >> 6); // SDK bit-length enum.
    }
    result(c, 0);
}
} // namespace

extern "C" void rr7_register_pamf_overrides(void) {
    static bool registered = false;
    if (registered) return;
    registered = true;
    ps3_hle_register_ctx(0x01067e22u, "cellPamfStreamTypeToEsFilterId", type_to_filter);
    ps3_hle_register_ctx(0x28b4e2c1u, "cellPamfReaderSetStreamWithTypeAndIndex", set_type_index);
    ps3_hle_register_ctx(0x44f5c9e3u, "cellPamfGetStreamOffsetAndSize", get_offset_size);
    ps3_hle_register_ctx(0x4de501b1u, "cellPamfReaderGetPresentationStartTime", start_time);
    ps3_hle_register_ctx(0x67fd273bu, "cellPamfReaderGetStreamInfo", get_info);
    ps3_hle_register_ctx(0x9ab20793u, "cellPamfReaderGetStreamTypeAndChannel", get_type_channel);
    ps3_hle_register_ctx(0xb8436ee5u, "cellPamfReaderInitialize", initialize);
    ps3_hle_register_ctx(0xca8181c1u, "cellPamfGetHeaderSize", get_header_size);
    ps3_hle_register_ctx(0xd0230671u, "cellPamfReaderGetNumberOfSpecificStreams", number_specific);
    ps3_hle_register_ctx(0xf61609d6u, "cellPamfReaderGetPresentationEndTime", end_time);
}
