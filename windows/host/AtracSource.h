#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <new>
#include <utility>

// The AV player can change the disc while the previous decoder is draining.
// Never reserve the entire RIFF when opening the next track. A packaged track
// is seekable. A guest ring buffer is not, so preserve just the bytes submitted
// by the guest in independently allocated pages for loop preroll.
class AtracSource {
    static constexpr uint32_t Page = 64 * 1024;
    using Block = std::unique_ptr<uint8_t[]>;
    std::unique_ptr<Block[]> pages_;
    uint32_t size_ = 0, written_ = 0, retired_ = 0;
    std::ifstream file_;
    uint64_t origin_ = 0;
    Block window_;
    uint32_t begin_ = 0, end_ = 0;

public:
    bool stream(uint32_t bytes) {
        if (!bytes || size_) return false;
        pages_.reset(new (std::nothrow) Block[1 + (bytes-1)/Page]);
        if (!pages_) return false;
        size_ = bytes;
        return true;
    }

    bool archive(std::ifstream&& file, uint64_t origin, uint32_t bytes) {
        if (!bytes || size_ || !file.is_open() || origin > uint64_t(INT64_MAX)-bytes) return false;
        window_.reset(new (std::nothrow) uint8_t[Page]);
        if (!window_) return false;
        file_ = std::move(file);
        origin_ = origin;
        size_ = bytes;
        return true;
    }

    // Only advance the cursor after the entire write succeeds. A failed
    // allocation can be retried without exposing a partial codec frame.
    bool append(const uint8_t* data, uint32_t n) {
        if (!pages_ || (!data && n) || n > size_-written_) return false;
        uint32_t pos = written_;
        while (n) {
            auto& block = pages_[pos/Page];
            if (!block) block.reset(new (std::nothrow) uint8_t[Page]);
            if (!block) return false;
            const uint32_t take = std::min(n, Page-pos%Page);
            std::memcpy(block.get()+pos%Page, data, take);
            data += take;
            pos += take;
            n -= take;
        }
        written_ = pos;
        return true;
    }

    void retire(uint32_t pos) {
        if (!pages_) return;
        const uint32_t target = std::min(pos,written_)/Page;
        while (retired_ < target) pages_[retired_++].reset();
    }

    bool copy(uint32_t pos, uint8_t* out, uint32_t n) {
        if (!out || pos > size_ || n > size_-pos) return false;
        if (pages_ && (pos/Page < retired_ || pos+n > written_)) return false;
        while (n) {
            uint32_t take;
            if (pages_) {
                const auto& block = pages_[pos/Page];
                if (!block) return false;
                take = std::min(n, Page-pos%Page);
                std::memcpy(out, block.get()+pos%Page, take);
            } else {
                if (!window_) return false;
                if (pos < begin_ || pos >= end_) {
                    begin_ = end_ = pos;
                    const auto fill = std::min(Page,size_-pos);
                    file_.clear();
                    file_.seekg(static_cast<std::streamoff>(origin_+pos));
                    if (!file_.read(reinterpret_cast<char*>(window_.get()),fill)) return false;
                    end_ += fill;
                }
                take = std::min(n, end_-pos);
                std::memcpy(out, window_.get()+(pos-begin_), take);
            }
            pos += take;
            out += take;
            n -= take;
        }
        return true;
    }
};
