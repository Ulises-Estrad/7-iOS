#include "AtracSource.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <vector>

int main(int argc, char** argv) {
    // The caller supplies a temporary file path in the build directory.
    assert(argc == 2);
    constexpr uint32_t page = 65536, size = 5 * page + 117, prefix = 219;
    std::vector<uint8_t> bytes(size);
    for (uint32_t i=0; i<size; ++i) bytes[i]=uint8_t(i*53u + (i>>8) + (i>>16));
    std::vector<uint8_t> packet(page*2 + 77);
    AtracSource stream;
    assert(!stream.stream(0) && stream.stream(size) && !stream.stream(size));
    assert(!stream.append(nullptr, 1));
    assert(stream.append(bytes.data(), page-5));
    assert(!stream.copy(page-22,packet.data(),23)); // crosses producer
    for (uint32_t pos=page-5; pos<size;) {
        auto take=std::min(1997u,size-pos);
        assert(stream.append(bytes.data()+pos,take));
        pos+=take;
    }
    assert(!stream.append(bytes.data(), 1));
    {
        std::ofstream file(argv[1],std::ios::binary);
        file.write(reinterpret_cast<char*>(bytes.data()+103),prefix);
        file.write(reinterpret_cast<char*>(bytes.data()),size);
        assert(file);
    }
    {
        AtracSource archive;
        assert(archive.archive(std::ifstream(argv[1],std::ios::binary),prefix,size));
        assert(!archive.append(bytes.data(), 1));
        for (AtracSource* source : {&stream, &archive}) {
            for (auto pos : {0u, page-7, 3*page+8, 6u, page+1, 0u, size-1}) {
                auto n=std::min(uint32_t(packet.size()),size-pos);
                assert(source->copy(pos,packet.data(),n));
                assert(!std::memcmp(packet.data(),bytes.data()+pos,n));
            }
            assert(!source->copy(size-3,packet.data(),4));
            assert(!source->copy(UINT32_MAX,packet.data(),20));
        }
        stream.retire(page+1);
        assert(!stream.copy(page-2,packet.data(),8));
        assert(stream.copy(page,packet.data(),8));
        assert(!std::memcmp(packet.data(),bytes.data()+page,8));
        archive.retire(size);
        assert(archive.copy(0,packet.data(),8));  // seek backward for a loop
        assert(!std::memcmp(packet.data(),bytes.data(),8));
        AtracSource truncated;
        assert(truncated.archive(std::ifstream(argv[1],std::ios::binary),prefix,size+1));
        assert(!truncated.copy(size-2,packet.data(),3));
        assert(truncated.copy(0,packet.data(),16));
        assert(!std::memcmp(packet.data(),bytes.data(),16));
    }
    assert(std::remove(argv[1]) == 0);
    std::puts("ATRAC page boundaries, short reads, loops and retirement passed");
}
