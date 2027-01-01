// Uses the local title ABI and WAVs. Does not boot the game or touch a save.
#include "Intro.cpp"
#include "NetDisc.cpp"
#include <cassert>
#include <set>
extern "C" {
uint8_t backing[1024 * 1024], *vm_base = backing;
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void *);
uint32_t vm_read32(uint64_t a) {
  uint32_t v;
  memcpy(&v, vm_base + a, 4);
  return __builtin_bswap32(v);
}
void vm_write16(uint64_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  memcpy(vm_base + a, &v, 2);
}
void vm_write32(uint64_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  memcpy(vm_base + a, &v, 4);
}
void vm_write64(uint64_t a, uint64_t v) {
  v = __builtin_bswap64(v);
  memcpy(vm_base + a, &v, 8);
}
uint8_t vm_read8(uint64_t x) { return backing[x]; }
void vm_write8(uint64_t x, uint8_t y) { backing[x] = y; }
void vm_write_bytes(uint64_t x, const void *src, uint32_t size) {
  assert(x + size <= sizeof backing);
  memcpy(backing + x, src, size);
}
void SevenLog(const char *, ...) {}
}
bool rr7_stock_music_start(uint32_t, uint32_t) { return false; }
bool rr7_stock_music_pause(uint32_t, bool) { return false; }
bool rr7_stock_music_gain(uint32_t, float) { return false; }
void rr7_stock_music_stop(uint32_t) {}
void rr7_stock_music_mix(float *, uint32_t) {}
void func_003FF7B4(ppu_context *c) {
  static unsigned next = 0x20000;
  auto size = c->gpr[3];
  assert(size && size <= 0x70000 - next);
  c->gpr[3] = next;
  next += (unsigned(size) + 15) & ~15u;
}
static unsigned seq;
void func_00404D80(ppu_context *c) { c->gpr[3] = seq++; }
void func_0012AB04(ppu_context *c) { c->gpr[3] = seq++; }
void func_002DE024(ppu_context *c) { rr7_net_disc_stop_owner(c); }
void func_001DA838(ppu_context *c) {
  if (!rr7_net_disc_count_for_disc(c))
    c->gpr[3] = 40;
}
void func_001DA910(ppu_context *c) {
  if (!rr7_net_disc_song_at(c))
    c->gpr[3] = c->gpr[5];
}
int main() {
  auto f = fopen("startup.bin", "rb");
  assert(f && fread(backing + 0x60000, 1, 60852, f) == 60852);
  fclose(f);
  SevenIntro(0x60000);
  for (unsigned off : {0x6800, 0x74ac, 0x817c, 0x9484}) {
    assert(vm_read32(0x60008 + off) == off - 4 &&
           vm_read32(0x6000c + off) == 1);
  }
  puts("PASS: four startup sequences use their own early completion callback");
  assert(tracks().size() == 40);
  ppu_context c{};
  c.gpr[1] = 0x90000;
  c.gpr[2] = 0x10000;
  uint32_t obj = 0x1000, table = 0x3000, stock = 0x4000;
  vm_write32(obj + 0x18, table);
  vm_write32(table + 0x10, 60);
  vm_write32(table + 0x18, 0xe0);
  vm_write32(table + 0x28, stock);
  c.gpr[3] = obj;
  rr7_net_disc_publish_rows(&c);
  assert(vm_read32(obj + 0x8c) == 80);
  auto check = [&](unsigned id, std::string_view s, bool scroll) {
    c.gpr[4] = id;
    assert(rr7_net_disc_lookup_text(&c));
    write_game_text(0x70000, s, scroll);
    assert(!memcmp(backing + 0x70000, backing + c.gpr[3],
                   menu_text_bytes(s, scroll)));
  };
  check(3003007, "Play the additional songs on Net Disc 2.", true);
  check(6005014, "Choose Disc 1 for the original songs, Net Disc 2 for additional songs, or Super Shuffle for both.", true);
  c.gpr[4] = 3003006;
  assert(!rr7_net_disc_lookup_text(&c));
  for (unsigned i = 0; i < 40; i++) {
    const auto &t = tracks()[i];
    assert(!t.artist.empty() && !t.description.empty());
    c.gpr[4] = 2;
    c.gpr[5] = i;
    assert(rr7_net_disc_song_at(&c) && c.gpr[3] == 40 + i);
    c.gpr[4] = 40 + i;
    assert(rr7_net_disc_song_position(&c) && c.gpr[3] == i);
    assert(rr7_net_disc_song_disc(&c) && c.gpr[3] == 2);
    assert(rr7_net_disc_get_row(&c));
    unsigned row = c.gpr[3];
    assert(vm_read32(row + 0x1c) == i);
    assert(rr7_net_disc_song_title(&c) && c.gpr[3] == vm_read32(row + 4));
    assert(rr7_net_disc_song_artist(&c) && c.gpr[3] == vm_read32(row + 12));
    check(vm_read32(row + 4), t.title, false);
    check(vm_read32(row + 12), t.artist, false);
    check(vm_read32(row + 8), t.description, true);
    vm_write32(obj + 0x140, 1);
    vm_write32(obj + 0x144, i);
    assert(rr7_av_last(obj, 0) == 39 &&
           rr7_av_available(obj, obj + 0x16c + 40 + i) &&
           rr7_av_play_id(obj, 0) == 40 + i && rr7_av_id(obj, 0) == 40 + i);
    c.gpr[3] = obj;
    c.gpr[4] = 40 + i;
    assert(rr7_net_disc_start(&c) && !c.gpr[3]);
    assert(voice.slot == i && vm_read32(obj + 0x11c) == 40 + i);
    c.gpr[3] = obj + 4;
    assert(rr7_race_music_pause(&c, true));
    float buf[16] = {};
    rr7_net_disc_mix(buf, 8);
    assert(!voice.cursor);
    c.gpr[3] = obj + 4;
    assert(rr7_race_music_pause(&c, false));
    voice.cursor = t.end - 4;
    rr7_net_disc_mix(buf, 8);
    assert(voice.cursor == t.start + 4);
    for (int k = 0; k < 16; k++)
      assert(
          buf[k] ==
          float((*voice.samples)[2 * (k < 8 ? t.end - 4 : t.start) + k % 8]) /
              32768.f);
    c.gpr[3] = obj + 4;
    rr7_net_disc_stop_owner(&c);
    assert(!playing);
  }
  puts("PASS: all 40 AV, race, pause rows, title/artist/scrolling blurb "
       "lookup, playback, pause, loop splice and stop");
  for (int both : {0, 1}) {
    memset(backing + obj, 0, 0x300);
    memset(backing + obj + 0x16c, 1, 40);
    vm_write8(obj + 0x20f, both);
    vm_write32(obj + 0x140, 1);
    vm_write32(obj + 0x148, 99);
    unsigned prev = 99;
    for (int cycle = 0; cycle < 3; cycle++) {
      std::set<unsigned> seen;
      for (int j = 0; j < (both ? 80 : 40); j++) {
        c.gpr[3] = obj;
        c.gpr[4] = uint32_t(-1);
        assert(rr7_av_choose_song(&c));
        unsigned disc = vm_read32(obj + 0x140), slot = vm_read32(obj + 0x144),
                 id = disc * 40 + slot;
        assert(slot < 40 && id != prev && seen.insert(id).second);
        prev = id;
        rr7_av_mark_played(obj, obj + 0x1bc + id);
        vm_write32(obj + 0x148, disc);
        vm_write32(obj + 0x14c, slot);
      }
    }
  }
  unsigned prev = 0, discslot = 99;
  for (unsigned j = 0; j < 800; j++) {
    assert(rr7_race_super_shuffle(&c, obj, prev) && c.gpr[3] < 80 &&
           c.gpr[3] != prev);
    prev = c.gpr[3];
    auto s = rr7_flyover_disc_position(2, 40, 0);
    assert(s != discslot && s < 40);
    discslot = s;
  }
  puts("PASS: repeated full AV / Super Shuffle cycles and 800 race selection "
       "and disc switch checks");
}
