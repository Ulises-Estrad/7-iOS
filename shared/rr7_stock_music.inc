// Included by atrac_overrides.cpp to use the existing RIFF parser and decoder.
#include "rr7_stock_music.h"

#include <array>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

extern const char* ppu_vfs_root;

namespace {

constexpr uint32_t RaceTracks = 40;
constexpr uint32_t Rate = 48000;
constexpr uint32_t BufferFrames = 32768;
constexpr uint32_t PrimingFrames = frame_samples * 4;

uint32_t nub_word(const uint8_t* p)
{
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

bool read_archive(std::ifstream& archive, uint64_t offset, void* dest, size_t bytes)
{
    archive.seekg(offset);
    return bool(archive.read(static_cast<char*>(dest), bytes));
}

bool open_race_track(uint32_t slot, State& decoder)
{
    const std::string_view root(ppu_vfs_root);
    const auto path = std::filesystem::path(std::u8string(root.begin(), root.end())) /
        "PS3_GAME" / "USRDIR" / "BGM.NUB";
    std::ifstream archive(path, std::ios::binary | std::ios::ate);
    if (!archive) return false;
    const uint64_t length = archive.tellg();

    std::array<uint8_t, 32> nub{};
    if (!read_archive(archive, 0, nub.data(), nub.size()) ||
        nub_word(nub.data()) != 0x00020100 || slot >= nub_word(nub.data()+12)) return false;
    const uint32_t archive_data = nub_word(nub.data()+16);
    const uint64_t toc_entry = uint64_t(nub_word(nub.data()+24)) + 4*slot;

    std::array<uint8_t, 4> address{};
    std::array<uint8_t, 28> entry{};
    if (toc_entry+address.size() > archive_data ||
        !read_archive(archive, toc_entry, address.data(), address.size())) return false;
    const uint32_t entry_offset = nub_word(address.data());
    if (uint64_t(entry_offset)+entry.size() > archive_data ||
        !read_archive(archive, entry_offset, entry.data(), entry.size()) ||
        std::memcmp(entry.data(), "at3\0", 4) || nub_word(entry.data()+12) != 3) return false;

    const uint64_t start = uint64_t(archive_data) + nub_word(entry.data()+24);
    const uint32_t stream_size = nub_word(entry.data()+20);
    std::array<uint8_t, 12> riff{};
    if (stream_size < riff.size() || start+stream_size > length ||
        !read_archive(archive, start, riff.data(), riff.size()) ||
        std::memcmp(riff.data(), "RIFF", 4)) return false;
    const uint64_t riff_size = uint64_t(le32(riff.data()+4)) + 8;
    if (riff_size < riff.size() || riff_size > stream_size || riff_size > max_file) return false;
    // Read only through the data chunk header. Seekable disc audio is
    // decoded from a single 64 KiB window, even for a long looping track.
    std::array<uint8_t, 4096> header;
    const auto n = std::min<size_t>(riff_size, header.size());
    if (!read_archive(archive, start, header.data(), n) ||
        parse(header.data(), uint32_t(n), decoder.t) ||
        decoder.t.channels != 6 || decoder.t.rate != Rate || !decoder.t.has_loop ||
        !decoder.bytes.archive(std::move(archive), start, decoder.t.file_size)) return false;

    auto& ffmpeg = rr7_ffmpeg::api();
    if (!ffmpeg.ready) return false;
    decoder.full = true;
    decoder.valid_prefix = decoder.t.file_size;
    decoder.packet = ffmpeg.av_packet_alloc();
    decoder.frame = ffmpeg.av_frame_alloc();
    return decoder.packet && decoder.frame && decoder.reset_codec() >= 0;
}

static bool stock_mix_audit()
{
    return false;
}

class RaceMusic {
public:
    explicit RaceMusic(uint32_t owner) : owner(owner) {}

    ~RaceMusic()
    {
        {
            std::lock_guard lock(mutex);
            stopped = true;
        }
        space.notify_one();
        if (worker.joinable()) worker.join();
    }

    bool start(uint32_t slot)
    {
        if (!open_race_track(slot, decoder)) return false;
        track_slot = slot;
        audit = stock_mix_audit();
        if (audit) std::fprintf(stderr,"[RR7 stock audit] created owner=%08x slot=%u\n",owner,slot);
        const Track& track = decoder.t;
        uint64_t start = track.first;
#ifdef RR7_NET_DISC_AUDIO_QA
        if (std::getenv("RR7_BACKGROUND_TEST") && std::getenv("RR7_STOCK_MUSIC_TEST_NEAR_WRAP")) {
            start = std::max(start, track.loop_end - std::min<uint64_t>(Rate*12, track.loop_end));
            decoder.next_frame = int64_t(start/frame_samples) - 2;
            decoder.next_frame = std::max<int64_t>(0, decoder.next_frame);
        }
#endif
        worker = std::thread(&RaceMusic::render, this, start);
        std::fprintf(stderr, "[RR7 stock music] Playing Disc 1 index %u, from %llu, loop %llu..%llu\n",
                     slot, (unsigned long long)(start-track.first),
                     (unsigned long long)(track.loop_start-track.first),
                     (unsigned long long)(track.loop_end-track.first));
        return true;
    }

    // Only the audio consumer and decoder thread share this queue. Neither
    // disk I/O nor the decoder runs under its lock.
    void mix(float* stereo, uint32_t frames)
    {
        std::lock_guard lock(mutex);
        if (audit && (mix_calls++ % 190u == 0))
            std::fprintf(stderr,"[RR7 stock audit] mix slot=%u paused=%d buffered=%u gain=%.3f\n",
                         track_slot,paused,available,gain);
        if (paused || (!primed && available < PrimingFrames)) return;
        primed = true;
        const uint32_t count = std::min(frames, available);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& sample = buffer[(read + i) % BufferFrames];
            stereo[2*i] += sample[0] * gain;
            stereo[2*i+1] += sample[1] * gain;
        }
        if (audit && count) {
            for (uint32_t i = 0; i < count; ++i) {
                const auto& frame = buffer[(read + i) % BufferFrames];
                peak = std::max(peak, std::max(std::abs(frame[0]), std::abs(frame[1])) * gain);
            }
            audited_frames += count;
            if (audited_frames >= 48000) {
                std::fprintf(stderr, "[RR7 stock mix] slot=%u frames=%u peak=%.5f gain=%.3f\n",
                             track_slot, audited_frames, peak, gain);
                audited_frames = 0;
                peak = 0.f;
            }
        }
        read = (read + count) % BufferFrames;
        available -= count;
        if (count < frames) primed = false;
        if (available <= BufferFrames-frame_samples) space.notify_one();
    }

    const uint32_t owner;
    // Set by the guest under the same controller lock that guards mix().
    bool paused = false;
    float gain = 1.f;

private:
    using Stereo = std::array<float, 2>;

    void render(uint64_t cursor)
    {
        const Track& track = decoder.t;
        std::array<Stereo, frame_samples> stereo;
        uint32_t write = 0;
        for (;;) {
            {
                std::unique_lock lock(mutex);
                space.wait(lock, [this] { return stopped || available <= BufferFrames-frame_samples; });
                if (stopped) return;
            }
            if (cursor == track.loop_end) cursor = track.loop_start;
            const auto rc = decoder.decode_frame(cursor / frame_samples);
            if (rc) {
                std::fprintf(stderr, "[RR7 stock music] ATRAC decode failed at sample %llu (0x%08x)\n",
                             (unsigned long long)cursor, rc);
                return;
            }
            const uint32_t begin = cursor % frame_samples;
            const uint32_t count = uint32_t(std::min<uint64_t>(frame_samples-begin, track.loop_end-cursor));
            // Same FL/FR, center and surround coefficients as cellAudio's stereo reduction.
            for (uint32_t i = 0; i < count; ++i) {
                const float* pcm = decoder.pcm.data()+begin+i;
                stereo[i][0] = pcm[0] * 0.707f + pcm[2*frame_samples] * 0.5f + pcm[4*frame_samples] * 0.5f;
                stereo[i][1] = pcm[frame_samples] * 0.707f + pcm[2*frame_samples] * 0.5f + pcm[5*frame_samples] * 0.5f;
            }
            {
                std::lock_guard lock(mutex);
                const uint32_t contiguous = std::min(count, BufferFrames-write);
                std::copy_n(stereo.begin(), contiguous, buffer.begin()+write);
                std::copy_n(stereo.begin()+contiguous, count-contiguous, buffer.begin());
                write = (write + count) % BufferFrames;
                available += count;
            }
            cursor += count;
        }
    }

    State decoder;
    std::array<Stereo, BufferFrames> buffer{};
    std::mutex mutex;
    std::condition_variable space;
    std::thread worker;
    uint32_t read = 0;
    uint32_t mix_calls = 0;
    bool audit = false;
    uint32_t track_slot = 0, audited_frames = 0;
    float peak = 0.f;
    uint32_t available = 0;
    bool stopped = false;
    bool primed = false;
};

std::mutex race_music_mutex;
std::unique_ptr<RaceMusic> race_music;

} // namespace

bool rr7_stock_music_start(uint32_t owner, uint32_t slot)
{
    if (!owner || !ppu_vfs_root || slot >= RaceTracks) return false;
    try {
        auto next = std::make_unique<RaceMusic>(owner);
        if (next->start(slot)) {
            std::lock_guard lock(race_music_mutex);
            race_music.swap(next);
            return true;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[RR7 stock music] %s\n", error.what());
    }
    std::fprintf(stderr, "[RR7 stock music] Could not open Disc 1 index %u in BGM.NUB\n", slot);
    return false;
}

void rr7_stock_music_stop(uint32_t owner)
{
    std::unique_ptr<RaceMusic> old;
    std::lock_guard lock(race_music_mutex);
    if (race_music && race_music->owner == owner) {
        if (stock_mix_audit()) std::fprintf(stderr,"[RR7 stock audit] stopped owner=%08x\n",owner);
        old.swap(race_music);
    }
}

bool rr7_stock_music_pause(uint32_t owner, bool paused)
{
    std::lock_guard lock(race_music_mutex);
    if (!race_music || race_music->owner != owner) return false;
    if (race_music->paused != paused && stock_mix_audit())
        std::fprintf(stderr,"[RR7 stock audit] pause owner=%08x value=%d\n",owner,paused);
    race_music->paused = paused;
    return true;
}

bool rr7_stock_music_gain(uint32_t owner, float gain)
{
    std::lock_guard lock(race_music_mutex);
    if (!race_music || race_music->owner != owner) return false;
    if (std::isfinite(gain)) race_music->gain = std::clamp(gain, 0.f, 1.f);
    return true;
}

void rr7_stock_music_mix(float* stereo, uint32_t frames)
{
    std::lock_guard lock(race_music_mutex);
    if (race_music) race_music->mix(stereo, frames);
}

void rr7_stock_music_shutdown()
{
    std::unique_ptr<RaceMusic> old;
    std::lock_guard lock(race_music_mutex);
    old.swap(race_music);
}
