#pragma once
#include "..\..\src\Configuration\Handle.h"
#include <windows.h>
#include <stdexcept>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>
#include "..\..\src\Configuration\ConfigurationStore.h"
#include "..\..\src\Settings\Session.h"
inline std::filesystem::path Self() {
    wchar_t path[32768]{}; GetModuleFileNameW(nullptr,path,32768); return path;
}
inline std::vector<char> Bytes(std::filesystem::path const& path) {
    std::ifstream file(path,std::ios::binary); return {std::istreambuf_iterator<char>(file),{}};
}
inline window_sweaters::configuration::Handle DenyReplacement(std::filesystem::path const& file) {
    window_sweaters::configuration::Handle handle(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
    if (!handle) throw std::runtime_error("Cannot hold the isolated configuration file");
    return handle;
}
inline window_sweaters::configuration::EditResult Save(window_sweaters::configuration::ConfigurationStore& store,
    window_sweaters::contracts::ConfigurationEdit edit) {
    return store.Submit(std::move(edit)).get();
}
inline window_sweaters::configuration::EditResult SaveAppearance(window_sweaters::configuration::ConfigurationStore& store,
    window_sweaters::contracts::AppearanceSettings const& next) {
    return Save(store,window_sweaters::contracts::AppearanceEdit{store.Committed().configuration,next});
}
inline void Settle(window_sweaters::settings::Session& session) {
    const auto deadline=GetTickCount64()+10000;
    const auto later=window_sweaters::settings::Session::Clock::now()+std::chrono::hours(1);
    while (session.Poll(later) || session.Saving()) {
        if (GetTickCount64()>deadline) throw std::runtime_error("Session edits did not settle");
        Sleep(1);
    }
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
