// Windows split-rows1228 catalog, menu rows, playback and selection.
#include "rr7_net_disc.h"
#include "rr7_stock_music.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>
extern "C" void SevenLog(const char*, ...);
extern "C" void vm_write_bytes(uint64_t, const void*, uint32_t);
extern "C" uint8_t* vm_base;
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);

namespace {

namespace fs = std::filesystem;

constexpr uint32_t DiscOneRows = 40;
constexpr uint32_t OriginalRows = 60;
constexpr uint32_t NetDiscCapacity = 60;
constexpr uint32_t RowBytes = 0xe0;
constexpr uint32_t TitleBytes = 68;
constexpr uint32_t TitleTextId = 0x6e660000;
constexpr uint32_t ArtistTextId = TitleTextId + NetDiscCapacity;
constexpr uint32_t DescriptionTextId = ArtistTextId + NetDiscCapacity;
constexpr uint32_t BlankTextId = DescriptionTextId + NetDiscCapacity;
constexpr uint32_t SampleRate = 48000;
constexpr uint32_t FrameBytes = 4;

enum class MusicLocation { Unspecified, Japan, Tokyo, Yokohama, LosAngeles };

struct TrackMetadata {
    std::string_view title;
    std::string_view artist;
    std::string_view description;
    MusicLocation location;
};

constexpr TrackMetadata track_metadata[] = {
#include "rr7_net_disc_metadata.inc"
};

struct Track {
    fs::path path;
    std::string title;
    std::string_view artist;
    std::string_view description;
    MusicLocation location = MusicLocation::Unspecified;
    uint32_t start = 0;
    uint32_t end = 0;
    uint64_t data_offset = 0;
};



using PcmSamples = std::shared_ptr<const std::vector<int16_t>>;

struct Voice {
    PcmSamples samples;
    uint32_t start = 0;
    uint32_t end = 0;
    uint32_t cursor = 0;
    uint32_t owner = 0;
    uint32_t slot = 0;
    uint64_t frames_played = 0;
    bool paused = false;
    float gain = 1.f;
};

std::mutex voice_mutex;
std::atomic<bool> playing = false;
Voice voice;
std::mutex catalog_mutex;
std::atomic<uint32_t> guest_rows = 0;
std::array<uint32_t, BlankTextId-TitleTextId+1> guest_text{};

uint32_t le32(const unsigned char* p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

bool load_wave(Track& track)
{
    std::ifstream file(track.path, std::ios::binary);
    std::array<unsigned char, 12> riff{};
    if (!file.read(reinterpret_cast<char*>(riff.data()), riff.size()) ||
        std::memcmp(riff.data(), "RIFF", 4) || std::memcmp(riff.data()+8, "WAVE", 4)) {
        return false;
    }

    const uint64_t file_size = uint64_t(le32(riff.data()+4)) + 8;
    file.seekg(0, std::ios::end);
    if (!file || uint64_t(file.tellg()) != file_size) return false;

    bool pcm_stereo = false;
    bool loop_found = false;
    uint32_t data_bytes = 0;
    for (uint64_t pos = 12; pos+8 <= file_size;) {
        std::array<unsigned char, 8> head{};
        file.seekg(pos);
        if (!file.read(reinterpret_cast<char*>(head.data()), head.size())) return false;
        const uint32_t size = le32(head.data()+4);
        pos += 8;
        if (pos + size > file_size) return false;
        if (std::memcmp(head.data(), "fmt ", 4) == 0 && size >= 16) {
            std::array<unsigned char, 16> fmt{};
            if (!file.read(reinterpret_cast<char*>(fmt.data()), fmt.size())) return false;
            pcm_stereo = le32(fmt.data()) == 0x20001 && le32(fmt.data()+4) == SampleRate &&
                         le32(fmt.data()+12) == 0x100004;
        } else if (std::memcmp(head.data(), "smpl", 4) == 0 && size >= 60) {
            std::array<unsigned char, 60> smpl{};
            if (!file.read(reinterpret_cast<char*>(smpl.data()), smpl.size())) return false;
            uint32_t inclusive_end = le32(smpl.data()+48);
            if (le32(smpl.data()+28) >= 1 && le32(smpl.data()+40) == 0 && inclusive_end != UINT32_MAX) {
                track.start = le32(smpl.data()+44);
                track.end = inclusive_end+1;
                loop_found = true;
            }
        } else if (std::memcmp(head.data(), "data", 4) == 0) {
            track.data_offset = pos;
            data_bytes = size;
        }
        pos += size + (size & 1);
    }

    return pcm_stereo && loop_found && data_bytes % FrameBytes == 0 && track.start < track.end &&
           track.end <= data_bytes / FrameBytes;
}

std::string lower_ascii(std::string s)
{
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a'-'A';
    }
    return s;
}

const std::vector<Track>& tracks()
{
    static const std::vector<Track> catalog = [] {
        std::vector<Track> found;
        const char* folder=std::getenv("PS3_VFS_ROOT");
        if (!folder) return found;
        const auto root = fs::path(folder) / "Net Disc 2";
        std::error_code ec;
        for (fs::directory_iterator it(root, ec), last; !ec && it != last; it.increment(ec)) {
            if (!it->is_regular_file(ec) || ec || lower_ascii(it->path().extension().string()) != ".wav") continue;
            Track track;
            track.path = it->path();
            track.title = track.path.stem().string();
            if (track.title.size() >= TitleBytes || !load_wave(track)) {
                std::fprintf(stderr, "[Net Disc 2] Could not read %s as a looped 48 kHz stereo WAV\n", track.title.c_str());
                continue;
            }
            for (const auto& metadata : track_metadata) {
                if (metadata.title != track.title) continue;
                track.artist = metadata.artist;
                track.description = metadata.description;
                track.location = metadata.location;
                break;
            }
            found.push_back(std::move(track));
        }
        std::sort(found.begin(), found.end(), [](const Track& a, const Track& b) {
            return lower_ascii(a.title) < lower_ascii(b.title);
        });
        if (found.size() > NetDiscCapacity) found.resize(NetDiscCapacity);
        const auto described=std::count_if(found.begin(),found.end(),[](const Track& t){
            return !t.description.empty() && !t.artist.empty();
        });
        SevenLog("Net Disc 2 loaded %zu tracks, %zu descriptions",found.size(),size_t(described));
        if (!found.empty()) std::fprintf(stderr, "[Net Disc 2] Read %zu looped WAVs\n", found.size());
        return found;
    }();
    return catalog;
}

#include "GraphicsGuest.inc"
uint32_t write_menu_text(uint32_t id, uint32_t position, std::string_view text, bool scrolling = false)
{
    guest_text[id-TitleTextId] = position;
    return write_game_text(position, text, scrolling);
}

bool custom_row(uint32_t id)
{
    return guest_rows.load(std::memory_order_acquire) != 0 && id >= DiscOneRows &&
           id-DiscOneRows < tracks().size();
}

bool load_samples(const Track& track, std::vector<int16_t>& samples)
{
    std::ifstream file(track.path, std::ios::binary);
    file.seekg(track.data_offset);
    if (!file) return false;
    samples.resize(size_t(track.end)*2);
    return bool(file.read(reinterpret_cast<char*>(samples.data()), std::streamsize(samples.size()*sizeof(int16_t))));
}

void assign_voice(uint32_t slot, uint32_t owner, uint32_t start_at, PcmSamples samples)
{
    const auto& track = tracks()[slot];
    Voice next{std::move(samples), track.start, track.end, start_at, owner, slot, 0};
    std::lock_guard<std::mutex> lock(voice_mutex);
    std::swap(voice, next);
    playing.store(true, std::memory_order_release);
}

 } // namespace
static uint32_t av_import_count()
{
    return guest_rows.load(std::memory_order_acquire) ? static_cast<uint32_t>(tracks().size()) : 0;
}

uint32_t rr7_av_last(uint32_t object, uint32_t stock_address)
{
    const uint32_t count = av_import_count();
    return count && vm_read32(object+0x140) == 1 ? count-1 : vm_read32(stock_address);
}

uint32_t rr7_av_available(uint32_t object, uint32_t address)
{
    const uint32_t index = address-(object+0x16c+DiscOneRows);
    const uint32_t count = av_import_count();
    if (count && index < NetDiscCapacity) return index < count;
    return vm_read8(address);
}

uint32_t rr7_av_id(uint32_t object, uint32_t original_address)
{
    if (av_import_count() && vm_read32(object+0x140)==1)
        return DiscOneRows+vm_read32(object+0x144);
    return vm_read32(original_address);
}

uint32_t rr7_av_play_id(uint32_t object, uint32_t original_id)
{
    if (av_import_count() && vm_read32(object+0x140)==1)
        return DiscOneRows+vm_read32(object+0x144);
    return original_id;
}

void rr7_av_mark_played(uint32_t object, uint32_t address)
{
    const uint32_t index = address-(object+0x1bc+DiscOneRows);
    if (index<av_import_count()) {
        const uint32_t byte = object+0x1bc+DiscOneRows+index/8;
        vm_write8(byte,vm_read8(byte)|(1u<<(index%8)));
    } else {
        vm_write8(address,1);
    }
}

bool rr7_av_choose_song(ppu_context* ctx)
{
    const uint32_t count = av_import_count();
    if (!count) return false;
    static_assert((NetDiscCapacity+7)/8<=DiscOneRows);
    const uint32_t obj = static_cast<uint32_t>(ctx->gpr[3]);
    const bool both = static_cast<int32_t>(ctx->gpr[4])<0 && vm_read8(obj+0x20f);
    const uint32_t current_disc = vm_read32(obj+0x140);
    if (!both && current_disc!=1) return false;
    const uint32_t begin = both ? 0 : DiscOneRows;
    const uint32_t end = DiscOneRows+count;
    const uint32_t last_disc = vm_read32(obj+0x148), last_slot = vm_read32(obj+0x14c);
    std::array<uint32_t,DiscOneRows+NetDiscCapacity> candidates{};
    unsigned size=0;
    for (unsigned pass=0; pass<3 && !size; ++pass) {
        if (pass==1) {
            for (uint32_t i=both?0:DiscOneRows; i<DiscOneRows+(count+7)/8; ++i)
                vm_write8(obj+0x1bc+i,0);
        }
        for (uint32_t id=begin; id<end; ++id) {
            const bool imported=id>=DiscOneRows;
            const uint32_t slot=imported?id-DiscOneRows:id;
            if (!imported && !vm_read8(obj+0x16c+slot)) continue;
            if (pass<2 && last_disc==uint32_t(imported) && last_slot==slot) continue;
            const auto bits=vm_read8(obj+0x1bc+(imported ? DiscOneRows+slot/8 : slot));
            if (imported ? (bits & (1u<<(slot%8))) : bits) continue;
            candidates[size++]=id;
        }
    }
    if (!size) return false;
    const uint32_t rng=static_cast<uint32_t>(call_guest(ctx,func_00404D80,0));
    const uint32_t selected=candidates[rng%size];
    const uint32_t disc=selected>=DiscOneRows;
    vm_write32(obj+0x140,disc);
    vm_write32(obj+0x144,selected-disc*DiscOneRows);
    if (both && vm_read8(obj+0x20e)) vm_write32(obj+0x15c,disc ? 0x3fc : 0x3fb);
    return true;
}

// Use the original BGM table so city and country follow the selected language.
// RR7 uses the same map coordinates for Tokyo and Yokohama at this scale.
static void write_music_location(uint32_t row, uint32_t stock, MusicLocation place)
{
    uint32_t reference;
    switch (place) {
    case MusicLocation::Japan:
    case MusicLocation::Tokyo:      reference = 0;  break; // Freak Out
    case MusicLocation::Yokohama:   reference = 2;  break; // Orbital Rock
    case MusicLocation::LosAngeles: reference = 28; break; // Falling Up Ward
    default: return;
    }
    const uint32_t source = stock + reference * RowBytes;
    if (place != MusicLocation::Japan)
        vm_write32(row+0x10, vm_read32(source+0x10));
    vm_write32(row+0x14, vm_read32(source+0x14));
    vm_write_bytes(row+0x20, vm_base+source+0x20, 8);
}

void rr7_net_disc_publish_rows(ppu_context* ctx)
{
    const auto& catalog = tracks();
    if (catalog.empty()) return;
    const uint32_t object = uint32_t(ctx->gpr[3]);
    const uint32_t table = vm_read32(object+0x18);
    if (!table || vm_read32(table+0x10) != OriginalRows || vm_read32(table+0x18) != RowBytes) return;

    std::lock_guard<std::mutex> lock(catalog_mutex);
    if (!guest_rows.load(std::memory_order_relaxed)) {
        const uint32_t stock = vm_read32(table+0x28);
        if (!stock || vm_read32(stock+DiscOneRows*RowBytes+0x1c) != 0) return;
        const uint32_t row_bytes = uint32_t(catalog.size())*RowBytes;
        uint32_t bytes = row_bytes+menu_text_bytes({});
        for (const auto& track : catalog) {
            bytes += menu_text_bytes(track.title)+menu_text_bytes(track.artist)+menu_text_bytes(track.description, true);
        }
        const uint32_t rows = uint32_t(call_guest(ctx, func_003FF7B4, bytes));
        if (!rows) return;
        uint32_t text = write_menu_text(BlankTextId, rows+row_bytes, {});
        for (uint32_t i = 0; i < catalog.size(); ++i) {
            const auto& track = catalog[i];
            const uint32_t row = rows + i*RowBytes;
            const uint32_t donor = stock + (DiscOneRows+i%(OriginalRows-DiscOneRows))*RowBytes;
            vm_write_bytes(row, vm_base+donor, RowBytes);
            vm_write32(row, DiscOneRows+i);
            vm_write32(row+4, TitleTextId+i);
            vm_write32(row+8, track.description.empty() ? BlankTextId : DescriptionTextId+i);
            vm_write32(row+0xc, track.artist.empty() ? BlankTextId : ArtistTextId+i);
            for (uint32_t offset = 0x10; offset <= 0x18; offset += 4) vm_write32(row+offset, BlankTextId);
            vm_write32(row+0x1c, i);
            write_music_location(row, stock, track.location);
            text = write_menu_text(TitleTextId+i, text, track.title);
            text = write_menu_text(ArtistTextId+i, text, track.artist);
            text = write_menu_text(DescriptionTextId+i, text, track.description, true);
        }
        guest_rows.store(rows, std::memory_order_release);
        std::fprintf(stderr, "[Net Disc 2] Published %zu titled music rows\n", catalog.size());
    }
    vm_write32(object+0x8c, DiscOneRows+uint32_t(catalog.size()));
}

bool rr7_net_disc_get_row(ppu_context* ctx)
{
    const uint32_t id = uint32_t(ctx->gpr[4]);
    if (!custom_row(id)) return false;
    ctx->gpr[3] = guest_rows.load(std::memory_order_acquire)+(id-DiscOneRows)*RowBytes;
    return true;
}

bool rr7_net_disc_is_downloaded(ppu_context* ctx)
{
    const uint32_t slot = uint32_t(ctx->gpr[3]);
    if (slot >= tracks().size() || !guest_rows.load(std::memory_order_acquire)) return false;
    ctx->gpr[3] = 1;
    return true;
}

bool rr7_net_disc_available(ppu_context* ctx)
{
    if (!custom_row(uint32_t(ctx->gpr[4]))) return false;
    ctx->gpr[3] = 1;
    return true;
}

#include "DiscHelp.inc"

// The original text builder caches a shaped line under its numeric message ID.
bool rr7_net_disc_lookup_text(ppu_context* ctx)
{
    static std::atomic<unsigned> seen{0};
    if (lookup_disc_help(ctx)) {
        if (!(seen.load(std::memory_order_relaxed)&1) && !(seen.fetch_or(1)&1))
            SevenLog("Net Disc 2 selector help");
        return true;
    }
    const uint32_t index = uint32_t(ctx->gpr[4])-TitleTextId;
    if (index >= guest_text.size() || !guest_rows.load(std::memory_order_acquire)) return false;
    if (!guest_text[index]) return false;
    if (index<3*NetDiscCapacity) {
        const unsigned group=index/NetDiscCapacity, flag=2u<<group;
        if (!(seen.load(std::memory_order_relaxed)&flag) && !(seen.fetch_or(flag)&flag))
            SevenLog("Net Disc 2 %s lookup slot=%u",
                group==2 ? "description" : group ? "artist" : "title",index%NetDiscCapacity);
    }
    ctx->gpr[3] = guest_text[index];
    return true;
}

// The flyover and pause selector use the game's second BGM catalog. Supply
// the same indices and text keys as the pre-race catalog for Disc 2.
bool rr7_net_disc_count_for_disc(ppu_context* ctx)
{
    if (uint32_t(ctx->gpr[4]) != 2 || !guest_rows.load(std::memory_order_acquire)) return false;
    ctx->gpr[3] = tracks().size();
    return true;
}

bool rr7_net_disc_song_at(ppu_context* ctx)
{
    if (uint32_t(ctx->gpr[4]) != 2 || !guest_rows.load(std::memory_order_acquire)) return false;
    const uint32_t position = uint32_t(ctx->gpr[5]);
    ctx->gpr[3] = position < tracks().size() ? DiscOneRows+position : UINT64_MAX;
    return true;
}

bool rr7_net_disc_song_disc(ppu_context* ctx)
{
    if (!custom_row(uint32_t(ctx->gpr[4]))) return false;
    ctx->gpr[3] = 2;
    return true;
}

bool rr7_net_disc_song_position(ppu_context* ctx)
{
    const uint32_t id = uint32_t(ctx->gpr[4]);
    if (!custom_row(id)) return false;
    ctx->gpr[3] = id-DiscOneRows;
    return true;
}

bool rr7_net_disc_song_title(ppu_context* ctx)
{
    const uint32_t id = uint32_t(ctx->gpr[4]);
    if (!custom_row(id)) return false;
    ctx->gpr[3] = TitleTextId+id-DiscOneRows;
    return true;
}

bool rr7_net_disc_song_artist(ppu_context* ctx)
{
    const uint32_t id = uint32_t(ctx->gpr[4]);
    if (!custom_row(id)) return false;
    const uint32_t slot = id-DiscOneRows;
    ctx->gpr[3] = tracks()[slot].artist.empty() ? BlankTextId : ArtistTextId+slot;
    return true;
}

// Horizontal disc switches run once per menu action. Vertical input stays with the guest.
static uint32_t choose_slot(uint32_t count, uint32_t previous)
{
    static thread_local std::mt19937 rng{std::random_device{}()};
    const bool exclude_previous = count > 1 && previous < count;
    const auto slot = std::uniform_int_distribution<uint32_t>(0, count - 1 - exclude_previous)(rng);
    return slot + (exclude_previous && slot >= previous);
}

uint32_t rr7_flyover_disc_position(uint32_t disc, uint32_t count, uint32_t stored)
{
    if ((disc != 1 && disc != 2) || !count) return stored;
    static thread_local std::array<uint32_t, 2> previous{UINT32_MAX, UINT32_MAX};
    auto& last = previous[disc - 1];
    last = choose_slot(count, last);
    return last;
}

// The guest catalog lists the available Disc 1 IDs in menu order. The Disc 2
// accessor supplies imported songs, including rows past the original table.
bool rr7_race_super_shuffle(ppu_context* ctx, uint32_t catalog, uint32_t previous_id)
{
    if (!catalog) return false;
    ppu_context query = *ctx;
    std::array<uint32_t, DiscOneRows + NetDiscCapacity> songs{};
    uint32_t size = 0, previous = UINT32_MAX;
    for (uint32_t disc = 1; disc <= 2; ++disc) {
        query.gpr[3] = catalog;
        query.gpr[4] = disc;
        func_001DA838(&query);
        const uint32_t count = uint32_t(query.gpr[3]);
        if (count > (disc == 1 ? DiscOneRows : NetDiscCapacity)) return false;
        for (uint32_t slot = 0; slot < count; ++slot) {
            query.gpr[3] = catalog;
            query.gpr[4] = disc;
            query.gpr[5] = slot;
            func_001DA910(&query);
            const uint32_t id = uint32_t(query.gpr[3]);
            if (id == UINT32_MAX) continue;
            if (id == previous_id) previous = size;
            songs[size++] = id;
        }
    }
    if (!size) return false;
    ctx->gpr[3] = songs[choose_slot(size, previous)];
    return true;
}

bool rr7_net_disc_random_song(ppu_context* ctx)
{
    if (!guest_rows.load(std::memory_order_acquire)) return false;
    // Use the game's RNG. Its original Net Disc weighting table has 20 rows.
    const uint32_t value = uint32_t(call_guest(ctx, func_0012AB04, 0));
    ctx->gpr[3] = DiscOneRows + value % tracks().size();
    return true;
}

bool rr7_net_disc_start(ppu_context* ctx)
{
    const uint32_t id = uint32_t(ctx->gpr[4]);
    if (!custom_row(id)) return false;
    const uint32_t slot = id-DiscOneRows;
    const uint32_t object = uint32_t(ctx->gpr[3]);
    const auto& track = tracks()[slot];
    // The installed app bundle is immutable. Reuse at most one decoded track.
    PcmSamples samples;
    {
        std::lock_guard lock(voice_mutex);
        if (voice.slot == slot) samples = voice.samples;
    }
    if (!samples) {
        auto pcm=std::make_shared<std::vector<int16_t>>();
        if (!load_samples(track,*pcm)) {ctx->gpr[3]=UINT64_MAX; return true;}
        samples=std::move(pcm);
    }
    call_guest(ctx, func_002DE024, object+4);
    vm_write32(object+0x11c,id);
    assign_voice(slot, object+4, 0, std::move(samples));
    SevenLog("Net Disc 2 playing id=%u slot=%u",id,slot);
    ctx->gpr[3]=0;
    return true;
}

void rr7_net_disc_stop_owner(ppu_context* ctx)
{
    const uint32_t owner = uint32_t(ctx->gpr[3]);
    rr7_stock_music_stop(owner);
    if (!playing.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(voice_mutex);
    if (voice.owner == owner) {
        voice.owner = 0;
        playing.store(false, std::memory_order_release);
    }
}

bool rr7_stock_disc_start(ppu_context* ctx)
{
    // The caller has already stopped the preceding selection. The stream
    // inside CStreamBgm starts at +4, the address used by the stop hook.
    const uint32_t owner = uint32_t(ctx->gpr[3])+4;
    unsigned slot=uint32_t(ctx->gpr[4]);
    bool ok=rr7_stock_music_start(owner,slot);
    SevenLog("Disc 1 start slot=%u opened=%d",slot,int(ok));
    if (!ok) return false;
    ctx->gpr[3] = 0;
    return true;
}

bool rr7_race_music_pause(ppu_context* ctx, bool paused)
{
    const uint32_t owner = uint32_t(ctx->gpr[3]);
    if (!rr7_stock_music_pause(owner, paused)) {
        std::lock_guard<std::mutex> lock(voice_mutex);
        if (!playing.load(std::memory_order_relaxed) || voice.owner != owner) return false;
        if (voice.paused != paused) {
            voice.paused = paused;
            std::fprintf(stderr, "[Net Disc 2] %s %s at frame %u\n", paused ? "Paused" : "Resumed",
                         tracks()[voice.slot].title.c_str(), voice.cursor);
        }
    }
    ctx->gpr[3] = 0;
    return true;
}

bool rr7_stock_disc_gain(ppu_context* ctx)
{
    // CStreamBgm passes a level in decibels. The guest converts it to amplitude
    // in func_0037B228, using the sound configuration's silence threshold.
    const uint32_t config_slot = vm_read32(uint32_t(ctx->gpr[2])-0x71d0);
    const uint32_t config = config_slot ? vm_read32(config_slot) : 0;
    float floor_db = -INFINITY;
    if (config) {
        const uint32_t bits = vm_read32(config+0x990);
        std::memcpy(&floor_db,&bits,sizeof(floor_db));
    }
    const float db = float(ctx->fpr[1]);
    const float amplitude = !std::isfinite(db) || db<=floor_db ? 0.f :
                            std::pow(10.f,std::min(db,0.f)/20.f);
    const uint32_t owner=uint32_t(ctx->gpr[3]);
    if (!rr7_stock_music_gain(owner,amplitude)) {
        std::lock_guard lock(voice_mutex);
        if (!owner || voice.owner!=owner) return false;
        voice.gain=amplitude;
    }
    ctx->gpr[3] = 0;
    return true;
}

extern "C" void rr7_net_disc_mix(float* stereo, uint32_t frames)
{
    rr7_stock_music_mix(stereo, frames);
    if (!playing.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(voice_mutex);
    if (!voice.owner || voice.paused) return;
    uint32_t out = 0;
    while (out < frames) {
        if (voice.cursor == voice.end) {
            voice.cursor = voice.start;
        }
        const uint32_t count = std::min(frames-out, voice.end-voice.cursor);
        const int16_t* pcm = voice.samples->data()+size_t(voice.cursor)*2;
        for (uint32_t i = 0; i < count*2; ++i) stereo[2*out+i] += float(pcm[i])*(voice.gain/32768.0f);
        out += count;
        voice.cursor += count;
        voice.frames_played += count;
    }
}
