#pragma once
#include "..\Contracts\Configuration.h"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <vector>

namespace window_sweaters::configuration {
inline constexpr std::uint32_t record_magic = 0x31535757;
inline constexpr std::uint16_t record_version = 8;
inline constexpr std::uint16_t record_kind = 1;
inline constexpr std::size_t record_header_size = 176;
enum class RecordSection : std::uint32_t { eligibility = 1, imports = 6, startup = 8, base_override = 9 };

inline void Put(std::span<std::byte> bytes, std::size_t offset, std::uint64_t value, std::size_t count) {
    for (std::size_t i=0;i<count;++i) bytes[offset+i]=std::byte((value>>(8*i))&255);
}
inline std::uint64_t Get(std::span<std::byte const> bytes, std::size_t offset, std::size_t count) {
    std::uint64_t value=0;
    for (std::size_t i=0;i<count;++i) value |= std::uint64_t(std::to_integer<unsigned>(bytes[offset+i]))<<(8*i);
    return value;
}
inline std::vector<std::byte> EncodeRecord(contracts::Configuration const& value) {
    using namespace contracts;
    if (value.design_id.size() > maximum_design_id_bytes) throw std::invalid_argument("Design identifier exceeds field bound");
    std::vector<std::byte> bytes(record_header_size);
    Put(bytes,0, record_magic, 4); Put(bytes,4, record_version, 2); Put(bytes,6, record_kind, 2);
    Put(bytes,56, value.revision, 8); Put(bytes,64, value.schema, 4);
    Put(bytes,68, value.paused ? 1 : 0, 4);
    Put(bytes,72, std::bit_cast<std::uint32_t>(value.border_width_dip), 4);
    Put(bytes,88, static_cast<std::uint32_t>(value.design_selection), 4);
    Put(bytes,92, static_cast<std::uint32_t>(value.stitch_style), 4);
    Put(bytes,96, static_cast<std::uint32_t>(value.material_style), 4);
    Put(bytes,100, std::bit_cast<std::uint32_t>(value.stitch_rows), 4);
    Put(bytes,104, value.yarn_argb, 4);
    Put(bytes,108, value.design_id.size(), 4);
    for (std::size_t i=0; i<value.design_id.size(); ++i)
        bytes[112+i]=std::byte(static_cast<unsigned char>(value.design_id[i]));
    auto section=[&](RecordSection tag,payload::Writer const& writer) {
        if (writer.bytes.size()+8>maximum_payload_bytes-bytes.size())
            throw std::length_error("Record exceeds aggregate bound");
        payload::Writer header; header.Number(static_cast<std::uint32_t>(tag)); header.Number(writer.bytes.size());
        bytes.insert(bytes.end(),header.bytes.begin(),header.bytes.end());
        bytes.insert(bytes.end(),writer.bytes.begin(),writer.bytes.end());
    };
    payload::Writer preferences; payload::Preferences(preferences,value.eligibility);
    section(RecordSection::eligibility,preferences);
    payload::Writer imports; payload::Imports(imports,value.imports); section(RecordSection::imports,imports);
    payload::Writer startup; startup.Number(static_cast<unsigned>(value.startup_desired)); section(RecordSection::startup,startup);
    payload::Writer base; base.Number(value.base_override?1:0); base.Number(value.base_override_argb);
    section(RecordSection::base_override,base);
    Put(bytes,8,bytes.size(),4); return bytes;
}
inline bool DecodeRecord(std::span<std::byte const> bytes, contracts::Configuration& value) {
    using namespace contracts;
    auto zero = [&](std::size_t at, std::size_t count) {
        return std::ranges::all_of(bytes.subspan(at,count),[](std::byte b) { return b==std::byte{}; });
    };
    if (bytes.size()<record_header_size || bytes.size()>maximum_payload_bytes || Get(bytes,0,4)!=record_magic ||
        Get(bytes,4,2)!=record_version || Get(bytes,6,2)!=record_kind || Get(bytes,8,4)!=bytes.size() ||
        !zero(12,44) || !zero(76,12) || Get(bytes,68,4)>1) return false;
    value={};
    value.revision=Get(bytes,56,8);
    value.schema=static_cast<std::uint32_t>(Get(bytes,64,4));
    value.paused=Get(bytes,68,4)==1;
    value.border_width_dip=std::bit_cast<float>(static_cast<std::uint32_t>(Get(bytes,72,4)));
    value.design_selection=static_cast<DesignSelection>(Get(bytes,88,4));
    value.stitch_style=static_cast<StitchStyle>(Get(bytes,92,4));
    value.material_style=static_cast<MaterialStyle>(Get(bytes,96,4));
    value.stitch_rows=std::bit_cast<float>(static_cast<std::uint32_t>(Get(bytes,100,4)));
    value.yarn_argb=static_cast<std::uint32_t>(Get(bytes,104,4));
    auto length=Get(bytes,108,4);
    if (length>maximum_design_id_bytes) return false;
    for (std::size_t i=0;i<64;++i) {
        auto character=std::to_integer<unsigned char>(bytes[112+i]);
        if (i<length) {
            if (!(character>='a' && character<='z') && !(character>='0' && character<='9') &&
                character!='-') return false;
            value.design_id+=static_cast<char>(character);
        } else if (character!=0) return false;
    }
    payload::Reader sections(bytes.subspan(record_header_size));
    std::set<RecordSection> seen;
    while (!sections.Done()) {
        std::uint64_t tag{},size{};
        if (!sections.Number(tag) || !sections.Number(size) || size>sections.bytes.size()-sections.offset ||
            !seen.insert(static_cast<RecordSection>(tag)).second) return false;
        payload::Reader section(sections.bytes.subspan(sections.offset,static_cast<std::size_t>(size)));
        sections.offset+=static_cast<std::size_t>(size);
        switch (static_cast<RecordSection>(tag)) {
        case RecordSection::eligibility:
            if (size>maximum_preference_bytes || !payload::Preferences(section,value.eligibility)) return false;
            break;
        case RecordSection::imports:
            if (size>maximum_import_metadata_bytes || !payload::Imports(section,value.imports)) return false;
            break;
        case RecordSection::startup: {
            std::uint64_t desired{};
            if (!section.Number(desired) || desired>1) return false;
            value.startup_desired=static_cast<startup::DesiredPreference>(desired);
            break;
        }
        case RecordSection::base_override: {
            std::uint64_t enabled{},argb{};
            if (!section.Number(enabled) || enabled>1 || !section.Number(argb)) return false;
            value.base_override=enabled==1;
            value.base_override_argb=static_cast<std::uint32_t>(argb);
            break;
        }
        default: return false;
        }
        if (!section.Done()) return false;
    }
    return seen.size()==4 && Valid(value);
}
}
