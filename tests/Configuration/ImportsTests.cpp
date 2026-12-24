#include "..\..\src\Configuration\ConfigurationRecord.h"
#include "..\..\src\Configuration\ConfigurationStore.h"
#include "..\..\src\Configuration\Storage.h"
#include "..\..\src\Settings\Session.h"
#include "..\..\src\Settings\Preview.h"
#include "..\..\src\Host\Appearance.h"
#include "TestSupport.h"
#include <objbase.h>
#include <fstream>

namespace {
using namespace window_sweaters;
using namespace contracts;
using namespace configuration;
int checks{};
void Check(bool value,char const* label) {
    ++checks;
    if (!value) throw std::runtime_error(std::string(label)+" (import assertion "+std::to_string(checks)+")");
}
void Write(std::filesystem::path const& file,std::string const& text) {
    std::ofstream output(file,std::ios::binary); output.write(text.data(),static_cast<std::streamsize>(text.size()));
}
void WriteRecord(std::filesystem::path const& path,std::vector<char> bytes) {
    Checksum(bytes);
    std::ofstream out(path,std::ios::binary); out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
}
applications::RunningApplicationWindow Window(std::uintptr_t hwnd,wchar_t const* path) {
    auto token=applications::TargetToken::FromTarget({hwnd,static_cast<std::uint32_t>(hwnd)+1000,hwnd+100,1},0);
    auto resolved=applications::ResolveMetadata(applications::NoPackagedIdentity{},applications::ExecutablePath{path});
    return {*token,std::make_shared<const applications::MetadataResult>(std::move(resolved))};
}
EditResult Import(ConfigurationStore& store,ImportMutation mutation) { return Save(store,std::move(mutation)); }
void Png(std::filesystem::path const& file,std::uint32_t first=0xffe02152u) {
    knitting::RasterImage image;
    image.width=2; image.height=2; image.stride=8;
    image.pixels={first,0xff37d0a6u,0,first};
    knitting::SavePng(image,file.c_str());
}
void Persistence(std::filesystem::path const& root) {
    auto directory=root/L"imports"; std::filesystem::create_directories(directory);
    auto png=directory/L"literal.png",replacement=directory/L"replacement.png",bad=directory/L"bad.png";
    Png(png); Png(replacement,0xff1357a9u); Write(bad,"not a PNG");
    auto first=Window(100,L"C:\\Fixture\\first\\Player.exe");
    auto second=Window(101,L"C:\\Fixture\\second\\Player.exe");
    auto unique=Window(102,L"C:\\Fixture\\Unique.exe");
    auto uniqueIdentity=std::get<applications::AppMetadata>(*unique.metadata).Identity();
    auto playerIdentity=std::get<applications::AppMetadata>(*first.metadata).Identity();
    std::string stable;
    std::uint64_t high=0;
    {
        ConfigurationStore store(directory);
        store.PublishApplications({first,second,unique});
        auto added=Import(store,AddPng{"literal",png.native()});
        Check(added.status==Status::saved && added.configuration.imports.charts.size()==1,"A local PNG is imported");
        const auto owned=store.Committed().catalogue;
        auto const& asset=owned->Charts()[0]; stable=asset.Id(); high=asset.ContentRevision();
        Check(high==1 && asset.Data().Cells()[0]==0xffe02152u && asset.Data().Cells()[1]==0xff37d0a6u &&
            asset.Data().Cells()[2]==0,"Imported PNG preserves literal cells and base-alpha sentinel");
        auto before=Bytes(Storage(directory).File());
        auto invalid=Import(store,ReplacePng{stable,bad.native(),{}});
        Check(invalid.status==Status::invalid && !invalid.import_failure.reason.empty() &&
            invalid.configuration==added.configuration && Bytes(Storage(directory).File())==before &&
            store.Committed().catalogue==owned,"Invalid replacement preserves disk bytes, immutable catalogue and saved revision");
        auto duplicate=Import(store,AddPng{"literal",replacement.native()});
        Check(duplicate.status==Status::invalid && duplicate.import_failure.code==static_cast<unsigned>(imports::ErrorCode::DuplicateName)+1,
            "Duplicate semantic name requires explicit replacement");
        auto selected=Import(store,SelectPng{stable});
        auto manual=integration::ImportedAppearance(selected.configuration.imports,store.Committed().catalogue);
        auto tile=host::MakeAppearance(selected.configuration,&manual);
        Check(tile.chart && tile.chart->argbCells==std::vector<std::uint32_t>{0xffe02152u,0xff37d0a6u,0,0xffe02152u},
            "The border appearance adapter consumes manually selected imported PNG without recoloring");
        auto previewConfig=selected.configuration;
        previewConfig.base_override=true;
        const auto preview=settings::MakeAppearance(previewConfig,&manual);
        Check(preview.chart && preview.chart->argbCells==tile.chart->argbCells &&
            preview.baseArgb==previewConfig.base_override_argb,
            "A selected PNG keeps its literal preview yarns when the base changes");
        auto changed=Import(store,ReplacePng{stable,replacement.native(),{}});
        Check(changed.status==Status::saved && changed.configuration.imports.charts[0].id==stable &&
            changed.configuration.imports.charts[0].revision==2,"Changed content retains asset identity");
        auto rules=Import(store,SetRulesText{"# keep spelling\nPlayer = #224466\nUnique = #113355 literal\nMissing = #abcdef\n"});
        Check(rules.status==Status::saved && rules.configuration.imports.diagnostics.size()==3 &&
            rules.configuration.imports.diagnostics[0].match==RuleMatch::ambiguous &&
            rules.configuration.imports.diagnostics[0].candidates.size()==2 &&
            rules.configuration.imports.diagnostics[2].match==RuleMatch::unmatched &&
            rules.configuration.imports.bindings.size()==1 &&
            rules.configuration.imports.bindings[0].application==uniqueIdentity,
            "Authoritative executable metadata exposes ambiguous and unmatched rules; only exact unique identity binds");
        auto byApp=rules.configuration; byApp.design_selection=DesignSelection::by_app;
        auto configured=SaveAppearance(store,byApp);
        auto personal=integration::ImportedAppearance(configured.configuration.imports,store.Committed().catalogue);
        auto app=host::MakeAppearance(configured.configuration,uniqueIdentity,{},colorways::AutomaticAppearance{
            0xff445566u,0xffeeeeeeu,0xffedae49u},{},&personal);
        Check(app.baseArgb==0xff113355u && app.chart && app.chart->semanticId==stable &&
            app.chart->argbCells[0]==0xff1357a9u,"Personal bound chart and color override icon proposal with literal PNG RGB");
        auto player=Import(store,SetAppColor{playerIdentity,0xff214365u,{}});
        auto plain=integration::ImportedAppearance(player.configuration.imports,store.Committed().catalogue);
        auto plainApp=host::MakeAppearance(player.configuration,playerIdentity,{},colorways::AutomaticAppearance{
            0xff777777u,0xffeeeeeeu,0xffedae49u},{},&plain);
        Check(plainApp.baseArgb==0xff214365u && !plainApp.chart,"Typed per-app color omission binds explicit PlainPattern, not icon fallback");
        auto shared=player.configuration; shared.design_selection=DesignSelection::shared_zigzag;
        auto sharedTile=host::MakeAppearance(shared,uniqueIdentity,{},colorways::AutomaticAppearance{
            0xff445566u,0xffeeeeeeu,0xffedae49u},{},&plain);
        Check(sharedTile.baseArgb==0xff113355u && sharedTile.chart && sharedTile.chart->semanticId=="automatic-zigzag" &&
            sharedTile.chart->argbCells[0]!=0xff1357a9u,"Shared Zigzag global priority retains personal base color but uses generated contrast");
        auto manualPlain=player.configuration; manualPlain.design_selection=DesignSelection::plain;
        auto explicitPlain=host::MakeAppearance(manualPlain,uniqueIdentity,{},std::nullopt,{},&plain);
        Check(explicitPlain.baseArgb==0xff113355u && !explicitPlain.chart,
            "Global plain pattern overrides personal chart while preserving public-resolver personal color priority");
        auto manualOriginal=manualPlain; manualOriginal.design_selection=DesignSelection::original; manualOriginal.design_id="messages";
        auto explicitOriginal=host::MakeAppearance(manualOriginal,uniqueIdentity,{},std::nullopt,{},&plain);
        Check(explicitOriginal.baseArgb==0xff113355u && explicitOriginal.chart &&
            explicitOriginal.chart->semanticId=="messages","Manual original theme wins pattern selection without erasing personal application color");
        auto manualImport=manualPlain; manualImport.imports.selected_id=stable;
        auto explicitImport=host::MakeAppearance(manualImport,uniqueIdentity,{},std::nullopt,{},&plain);
        Check(explicitImport.baseArgb==0xff113355u && explicitImport.chart && explicitImport.chart->semanticId==stable &&
            explicitImport.chart->argbCells[0]==0xff1357a9u,"Selected manual PNG wins global pattern with personal base color and literal user yarn");
        auto taller=player.configuration; taller.stitch_rows=7.f;
        Check(SaveAppearance(store,taller).configuration.imports==player.configuration.imports,
            "Appearance edits leave imports alone");
        auto blocked=Import(store,RemovePng{stable});
        Check(blocked.status==Status::invalid && store.Committed().catalogue->FindById(stable),
            "Removing a non-built-in chart referenced by saved rules fails before mutation");
        Import(store,SetRulesText{"Player = #224466\nUnique = #113355\nMissing = #abcdef\n"});
        auto removed=Import(store,RemovePng{stable});
        Check(removed.status==Status::saved && removed.configuration.imports.charts.empty() &&
            removed.configuration.imports.high_water==2 && removed.configuration.imports.selected_id.empty(),
            "Final asset removal retains catalogue high-water and safely clears manual selection");
        before=Bytes(Storage(directory).File());
        auto restored=Storage(directory).Load();
        Check(restored.state==StorageState::ready && restored.configuration==removed.configuration &&
            restored.catalogue->Charts().empty() && restored.catalogue->RevisionHighWater()==2 &&
            Bytes(Storage(directory).File())==before,"Restart restores exact bindings, diagnostics and empty high-water without startup rewrite");
    }
    ConfigurationStore restarted(directory);
    restarted.PublishApplications({unique});
    const auto loaded=restarted.Committed().configuration;
    Check(loaded.imports.diagnostics[0].match==RuleMatch::ambiguous &&
        loaded.imports.diagnostics[0].candidates.size()==2,"Restart does not rebind an originally ambiguous rule to currently unique metadata");
    auto readded=Import(restarted,AddPng{"literal",png.native()});
    Check(readded.status==Status::saved && readded.configuration.imports.charts[0].id==stable &&
        readded.configuration.imports.charts[0].revision==3 && readded.configuration.imports.high_water>high,
        "Remove all, restart, reimport same pixels allocates a strictly increasing numeric revision");
    auto rulefile=directory/L"rules.txt"; Write(rulefile,"Unique = #010203 literal\n");
    auto fromFile=Import(restarted,ReadRulesFile{rulefile.native()});
    Check(fromFile.status==Status::saved && fromFile.configuration.imports.document=="Unique = #010203 literal\n",
        "Native local rules-file operation reads, validates and persists exact declarative text");
    auto missing=Import(restarted,AddPng{"absent",(directory/L"absent.png").native()});
    Check(missing.status==Status::invalid && !missing.import_failure.reason.empty(),"Missing local PNG produces explicit error and preserves the saved imports");
    auto invalidRules=Import(restarted,SetRulesText{"Unique = #bad\n"});
    Check(invalidRules.status==Status::invalid && invalidRules.import_failure.line==1 &&
        invalidRules.configuration.imports.document==fromFile.configuration.imports.document,
        "Invalid declarative edit preserves prior document and per-rule diagnostics");
}
void LegacyStartupSchema(std::filesystem::path const& root,unsigned schema) {
    auto directory=root/(L"imports-schema"+std::to_wstring(schema)); Storage storage(directory);
    Configuration old; old.revision=47; old.paused=true; old.border_width_dip=23.5f;
    old.design_selection=DesignSelection::shared_zigzag; old.stitch_style=StitchStyle::garter;
    old.material_style=MaterialStyle::plain; old.stitch_rows=9.5f; old.yarn_argb=0xff172839u;
    auto identity=*applications::AppIdentity::FromExecutablePath(L"C:\\Fixture\\Saved.exe");
    applications::EligibilityMutation edit; edit.defaultEnabled=false;
    edit.edits.emplace_back(applications::SetApplicationPreference{identity,true});
    old.eligibility=std::get<applications::EligibilityPreferences>(old.eligibility.Apply(edit));
    Check(storage.Save(old)==0,"Create isolated schema migration fixture");
    auto bytes=Bytes(storage.File());
    std::uint32_t frameLength=0;
    for (unsigned i=0;i<4;++i) frameLength|=static_cast<unsigned char>(bytes[12+8+i])<<(8*i);
    auto offset=12+record_header_size;
    while (offset<12+frameLength) {
        std::uint32_t tag=0,size=0;
        for (unsigned i=0;i<4;++i) {
            tag|=static_cast<unsigned char>(bytes[offset+i])<<(8*i);
            size|=static_cast<unsigned char>(bytes[offset+4+i])<<(8*i);
        }
        if ((schema==4 && tag==6) || tag==8 || tag==9) { bytes.erase(bytes.begin()+offset,bytes.begin()+offset+8+size); frameLength-=8+size; }
        else offset+=8+size;
    }
    if (schema==4) bytes.resize(12+frameLength+4);
    Put(bytes,4,schema); Put(bytes,8,bytes.size());
    Put(bytes,12+4,schema+1,2); Put(bytes,12+64,schema); Put(bytes,12+8,frameLength);
    WriteRecord(storage.File(),bytes); auto exact=Bytes(storage.File());
    auto loaded=storage.Load();
    Check(loaded.state==StorageState::ready && loaded.configuration==old && loaded.catalogue->RevisionHighWater()==0 &&
        Bytes(storage.File())==exact,"Schema4/5 migrates exact appearance and exclusion fields with startup off in memory without rewrite");
    auto malformed=bytes; Put(malformed,12+68,2); WriteRecord(storage.File(),malformed);
    auto corrupt=Bytes(storage.File());
    Check(storage.Load().state==StorageState::corrupt && storage.Save({})!=0 && Bytes(storage.File())==corrupt,
        "Invalid legacy startup migration preserves exact malformed file instead of inventing saved defaults");
}
void SessionCases(std::filesystem::path const& root) {
    auto directory=root/L"imports-session"; std::filesystem::create_directories(directory);
    auto png=directory/L"session.png"; Png(png);
    ConfigurationStore store(directory);
    settings::Session session(store);
    session.Submit(AddPng{"session",png.native()});
    Check(session.Saving(settings::EditKind::imports) && session.Committed().imports.charts.empty(),
        "An import is not shown as saved before it is validated");
    Settle(session);
    const auto saved=session.Committed();
    Check(session.Outcome(settings::EditKind::imports).status==Status::saved && saved.imports.charts.size()==1 &&
        session.Catalogue()->FindById(saved.imports.charts[0].id),"The saved import and its pixels reach the window together");
    session.Submit(AddPng{"session",png.native()}); Settle(session);
    Check(session.Outcome(settings::EditKind::imports).status==Status::invalid &&
        !session.Outcome(settings::EditKind::imports).import_failure.reason.empty() && session.Committed()==saved,
        "A rejected import reports its reason and keeps the saved imports");
}
void StorageFailureAndShadow(std::filesystem::path const& root) {
    auto directory=root/L"imports-storage-failure"; std::filesystem::create_directories(directory);
    auto png=directory/L"shadow.png",changed=directory/L"changed.png";
    Png(png); Png(changed,0xff102938u);
    ConfigurationStore store(directory);
    auto added=Import(store,AddPng{"atelier-messages",png.native()});
    Check(added.status==Status::saved,"An import may shadow an authored semantic name");
    const auto owned=store.Committed().catalogue;
    auto id=owned->Charts()[0].Id();
    auto cfg=added.configuration; cfg.design_selection=DesignSelection::original; cfg.design_id="messages";
    integration::ImportedAppearance imported(cfg.imports,owned);
    auto shadow=host::MakeAppearance(cfg,&imported);
    auto source=designs::ws_design_chart_by_name("atelier-messages");
    Check(shadow.chart && shadow.chart->semanticId==id && shadow.chart->appearance.flags==source->flags &&
        shadow.chart->argbCells[0]==0xffe02152u,"Imported shadow resolves before built-in with exact retained source material and literal RGB");
    auto overridden=cfg; overridden.base_override=true;
    for (auto const& tile : {host::MakeAppearance(overridden,&imported),settings::MakeAppearance(overridden,&imported)})
        Check(tile.baseArgb==overridden.base_override_argb && tile.chart && tile.chart->semanticId==id &&
            tile.chart->argbCells==shadow.chart->argbCells && tile.chart->appearance==shadow.chart->appearance,
            "Borders and preview use the literal named PNG over the recolored built-in design");
    auto bytes=Bytes(Storage(directory).File());
    const ReplacePng replace{id,changed.native(),{}};
    {
        auto held=DenyReplacement(Storage(directory).File());
        auto failed=Import(store,replace);
        Check(failed.status==Status::storage_error && failed.configuration==added.configuration &&
            store.Committed().catalogue==owned && Bytes(Storage(directory).File())==bytes,
            "Failed import replacement retains the old file bytes and chart snapshot");
    }
    auto retry=Import(store,replace);
    Check(retry.status==Status::saved && retry.configuration.imports.charts[0].revision==2,
        "A failed save consumes no revision and the retry succeeds");
    auto removed=Import(store,RemovePng{id});
    integration::ImportedAppearance empty(removed.configuration.imports,store.Committed().catalogue);
    cfg.imports=removed.configuration.imports;
    auto restored=host::MakeAppearance(cfg,&empty);
    std::vector<std::uint32_t> authored;
    for (std::uint32_t y=0;y<source->height;++y)
        for (std::uint32_t x=0;x<source->width;++x) authored.push_back(designs::ws_design_cell_argb(source,x,y));
    Check(restored.chart && restored.chart->semanticId=="messages" &&
        restored.chart->argbCells==authored,
        "Removing an imported authored shadow restores exact immutable authored chart");
    auto held=store.Committed().catalogue;
    auto memory=Import(store,AddPng{"large-local",png.native()});
    Check(memory.status==Status::saved && held->Charts().empty() && held->RevisionHighWater()==2,
        "Published immutable catalogue remains valid when later mutation replaces the owned snapshot");
}
void OrdinaryEditsChainAfterImport(std::filesystem::path const& root,bool reset) {
    auto directory=root/(reset?L"imports-reset-chain":L"imports-design-chain");
    std::filesystem::create_directories(directory);
    auto png=directory/L"chain.png"; Png(png);
    ConfigurationStore store(directory);
    auto added=Import(store,AddPng{"chain",png.native()});
    auto selected=Import(store,SelectPng{added.configuration.imports.charts[0].id});
    Check(selected.status==Status::saved && selected.configuration.imports.high_water==1,"An imported chart is selected");
    settings::Session session(store);
    if (reset) session.Submit(ResetEdit{});
    else {
        auto design=session.Controls(); design.design_selection=DesignSelection::by_app; design.design_id.clear();
        session.Change(design); session.Flush();
    }
    auto wider=session.Controls(); wider.border_width_dip=27.f;
    session.Change(wider); Settle(session);
    const auto settled=session.Committed();
    Check(settled.revision==selected.configuration.revision+2 && settled.border_width_dip==27.f &&
        settled.imports.selected_id.empty() && settled.imports.high_water==1 &&
        settled.design_selection==(reset?Configuration{}.design_selection:DesignSelection::by_app) &&
        (reset?settled.imports.charts.empty():settled.imports.charts.size()==1),
        reset?"Width changed right after a reset is saved on top of the reset":
            "Width changed right after a design switch is saved and the switch clears the selected PNG");
    Check(Storage(directory).Load().configuration==settled,"The final state is on disk");
}
void AboveRecordLimit(std::filesystem::path const& root) {
    auto directory=root/L"imports-large"; std::filesystem::create_directories(directory);
    auto png=directory/L"large.png"; Png(png,0xff918273u);
    auto bytes=Bytes(png);
    std::vector<char> chunk(4+4+1024*1024+128+4);
    const auto length=chunk.size()-12;
    for (unsigned i=0;i<4;++i) chunk[i]=static_cast<char>((length>>(8*(3-i)))&255);
    chunk[4]='p'; chunk[5]='A'; chunk[6]='D'; chunk[7]='d';
    std::uint32_t crc=0xffffffff;
    for (std::size_t i=4;i<chunk.size()-4;++i) {
        crc^=static_cast<unsigned char>(chunk[i]);
        for (unsigned bit=0;bit<8;++bit) crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));
    }
    crc=~crc;
    for (unsigned i=0;i<4;++i) chunk[chunk.size()-4+i]=static_cast<char>((crc>>(8*(3-i)))&255);
    bytes.insert(bytes.end()-12,chunk.begin(),chunk.end());
    { std::ofstream out(png,std::ios::binary); out.write(bytes.data(),static_cast<std::streamsize>(bytes.size())); }
    ConfigurationStore store(directory);
    auto saved=Import(store,AddPng{"large-local",png.native()});
    Check(saved.status==Status::saved && Bytes(Storage(directory).File()).size()>maximum_payload_bytes &&
        EncodeRecord(saved.configuration).size()<2048,"A PNG above 1 MiB is saved outside the bounded record");
    Storage storage(directory);
    auto loaded=storage.Load();
    Check(loaded.state==StorageState::ready && loaded.catalogue->Charts()[0].Data().EncodedPng().size()==bytes.size(),
        "The file restores a PNG larger than the record limit");

    auto original=Bytes(storage.File());
    Check(storage.Save(loaded.configuration,loaded.catalogue)==ERROR_SUCCESS && Bytes(storage.File())==original,
        "Saving an unchanged restored catalogue preserves the complete record byte for byte");
    auto reject=[&](std::vector<char> damaged,char const* label) {
        WriteRecord(storage.File(),std::move(damaged));
        auto before=Bytes(storage.File());
        Check(storage.Save(loaded.configuration,loaded.catalogue)==ERROR_INVALID_DATA &&
            Bytes(storage.File())==before,label);
    };
    constexpr std::size_t record_offset=12;
    auto configuration=loaded.configuration;
    auto damaged=original;
    auto chart_section=std::span(damaged).first(damaged.size()-sizeof(std::uint32_t)).subspan(record_offset+EncodeRecord(configuration).size());
    auto& last_png_checksum_byte=chart_section.back();
    last_png_checksum_byte^=1;
    reject(std::move(damaged),"Matching chart descriptors do not authorize replacing a damaged saved PNG");
    ++configuration.imports.charts.front().width;
    auto record=EncodeRecord(configuration);
    std::transform(record.begin(),record.end(),original.begin()+record_offset,[](std::byte b){return std::to_integer<char>(b);});
    reject(std::move(original),"Matching PNG bytes do not authorize replacing inconsistent saved chart metadata");
}
}
int RunImportsTests(std::filesystem::path const& root) {
    auto apartment=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    struct Apartment { HRESULT result; ~Apartment() {if (SUCCEEDED(result)) CoUninitialize();} } cleanup{apartment};
    Check(SUCCEEDED(apartment),"Imports COM apartment");
    checks=0; Persistence(root); LegacyStartupSchema(root,4); LegacyStartupSchema(root,5); SessionCases(root); StorageFailureAndShadow(root); AboveRecordLimit(root);
    OrdinaryEditsChainAfterImport(root,false); OrdinaryEditsChainAfterImport(root,true); return checks;
}
