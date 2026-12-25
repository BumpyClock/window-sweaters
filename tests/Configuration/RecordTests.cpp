#include "..\..\src\Configuration\Storage.h"
#include "TestSupport.h"
#include <stdexcept>
#include <string>

namespace {
using namespace window_sweaters;
using namespace contracts;
using namespace configuration;
int checks{};
void Check(bool value,char const* label) { ++checks; if (!value) throw std::runtime_error(label); }
constexpr unsigned char chart_png[]={
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x02,0x00,0x00,0x00,0x02,0x08,0x06,0x00,0x00,0x00,0x72,0xb6,0x0d,
    0x24,0x00,0x00,0x00,0x1d,0x49,0x44,0x41,0x54,0x78,0x01,0x01,0x12,0x00,0xed,0xff,
    0x00,0xe0,0x21,0x52,0xff,0x37,0xd0,0xa6,0xff,0x00,0x00,0x00,0x00,0x00,0xe0,0x21,
    0x52,0xff,0x46,0xeb,0x07,0x51,0x0b,0x81,0xe1,0x57,0x00,0x00,0x00,0x00,0x49,0x45,
    0x4e,0x44,0xae,0x42,0x60,0x82,};
applications::AppMetadata Unique() {
    return std::get<applications::AppMetadata>(applications::ResolveMetadata(
        applications::NoPackagedIdentity{},applications::ExecutablePath{L"C:\\Fixture\\Unique.exe"}));
}
ImportCandidate Import(ImportCandidate const& current,ImportMutation const& edit) {
    applications::AppMetadata const metadata[]={Unique()};
    auto prepared=PrepareImport(current.preferences,current.catalogue,edit,metadata);
    Check(std::holds_alternative<ImportCandidate>(prepared),"Synthetic import prepares");
    return std::get<ImportCandidate>(std::move(prepared));
}
}
int RunRecordTests(std::filesystem::path const& root) {
    checks=0;
    auto directory=root/L"record"; std::filesystem::create_directories(directory);
    auto png=directory/L"chart.png";
    { std::ofstream file(png,std::ios::binary); file.write(reinterpret_cast<char const*>(chart_png),sizeof(chart_png)); }
    ImportCandidate imported{{},std::make_shared<const imports::ImportCatalogue>()};
    imported=Import(imported,AddPng{"literal",png.native()});
    imported=Import(imported,SetRulesText{"# keep spelling\nUnique = #113355 literal\nMissing = #abcdef\n"});
    imported=Import(imported,SelectPng{imported.preferences.charts[0].id});

    Configuration value;
    value.revision=0x0102030405060708u; value.paused=true; value.border_width_dip=24.5f;
    value.design_selection=DesignSelection::original; value.design_id="finder";
    value.stitch_style=StitchStyle::rib; value.material_style=MaterialStyle::plain;
    value.stitch_rows=7.5f; value.yarn_argb=0xff102030u;
    value.base_override=true; value.base_override_argb=0xff405060u;
    value.startup_desired=startup::DesiredPreference::On;
    applications::EligibilityMutation choices; choices.defaultEnabled=false;
    choices.edits.emplace_back(applications::SetApplicationPreference{Unique().Identity(),true});
    choices.edits.emplace_back(applications::SetApplicationPreference{
        *applications::AppIdentity::FromPackagedAumid(L"Fixture.Editor_8wekyb3d8bbwe!App"),false});
    value.eligibility=std::get<applications::EligibilityPreferences>(value.eligibility.Apply(choices));
    value.imports=imported.preferences;

    Storage storage(directory/L"saved");
    Check(storage.Save(value,imported.catalogue)==ERROR_SUCCESS,"Fully populated record saves");
    auto bytes=Bytes(storage.File());
    std::uint32_t crc=0;
    for (std::size_t i=0;i<4;++i) crc|=std::uint32_t(static_cast<unsigned char>(bytes[bytes.size()-4+i]))<<(8*i);
    Check(bytes.size()==1168 && crc==0xb45f80f9u,"Saved schema 7 bytes match files written by released versions");
    auto loaded=storage.Load();
    Check(loaded.state==StorageState::ready && loaded.configuration==value &&
        loaded.catalogue->Charts().size()==1,"Every persisted field survives reload");
    return checks;
}
