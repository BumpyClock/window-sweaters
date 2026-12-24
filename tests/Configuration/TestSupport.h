#pragma once
#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>
inline std::filesystem::path Self() {
    wchar_t path[32768]{}; GetModuleFileNameW(nullptr,path,32768); return path;
}
inline std::vector<char> Bytes(std::filesystem::path const& path) {
    std::ifstream file(path,std::ios::binary); return {std::istreambuf_iterator<char>(file),{}};
}
inline void Put(std::vector<char>& bytes,std::size_t offset,std::uint64_t value,std::size_t count=4) {
    for (std::size_t i=0;i<count;++i) bytes[offset+i]=static_cast<char>((value>>(8*i))&255);
}
inline void Checksum(std::vector<char>& bytes) {
    std::uint32_t crc=0xffffffff;
    for (std::size_t i=0;i<bytes.size()-4;++i) {
        crc^=static_cast<unsigned char>(bytes[i]);
        for (unsigned bit=0;bit<8;++bit) crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));
    }
    Put(bytes,bytes.size()-4,static_cast<std::uint32_t>(~crc));
}
