#include "..\..\src\Configuration\Storage.h"
#include "..\..\src\Configuration\Pipe.h"
#include "..\..\src\Settings\Session.h"
#include "..\..\src\Settings\Preview.h"
#include "..\..\src\Integration\IconAppearance.h"
#include "..\..\src\Host\Appearance.h"
#include "TestSupport.h"
#include <condition_variable>
#include <fstream>
#include <mutex>

namespace {
using namespace window_sweaters;
using namespace window_sweaters::contracts;
unsigned checks{};
void Check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}
void WriteRecord(const std::filesystem::path& path, std::vector<char> bytes) {
    Checksum(bytes);
    std::ofstream output(path,std::ios::binary|std::ios::trunc);
    output.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    if (!output) throw std::runtime_error("Cannot write isolated schema fixture");
}
applications::AppIdentity Exe(std::wstring_view value) {
    auto identity=applications::AppIdentity::FromExecutablePath(value);
    if (!identity) throw std::runtime_error("Invalid icon identity fixture");
    return *identity;
}
void SaltAndPreview() {
    const auto lower=Exe(L"C:\\Private\\élan.exe");
    const auto upper=Exe(L"c:\\PRIVATE\\ÉLAN.EXE");
    auto a=integration::MakeIconInput(lower,lower.Key());
    auto b=integration::MakeIconInput(upper,upper.Key());
    const auto& first=std::get<icon_yarn::IconInput>(a);
    const auto& second=std::get<icon_yarn::IconInput>(b);
    Check(lower==upper && first.canonicalAppIdentity==second.canonicalAppIdentity,
        "Ordinal-equal executable identities have identical kind-prefixed UTF8 motif salts");
    icon_yarn::IconPixels icon{};
    icon.fill({51,119,221,255});
    Check(first.canonicalAppIdentity.starts_with("exe:") &&
        icon_yarn::SamplePalette(icon,first.canonicalAppIdentity)==icon_yarn::SamplePalette(icon,second.canonicalAppIdentity),
        "Canonical motif seed is independent of image case and process lifetime");
    const auto packageA=*applications::AppIdentity::FromPackagedAumid(L"PrivateApp_8wekyb3d8bbwe!App");
    const auto packageB=*applications::AppIdentity::FromPackagedAumid(L"PrivateApp_8wekyb3d8bbwe!app");
    Check(std::get<icon_yarn::IconInput>(integration::MakeIconInput(packageA,{})).canonicalAppIdentity !=
        std::get<icon_yarn::IconInput>(integration::MakeIconInput(packageB,{})).canonicalAppIdentity,
        "Package AUMIDs retain exact ordinal case");
    Check(std::holds_alternative<icon_yarn::Fallback>(
        integration::MakeIconInput(lower,std::wstring(4097,L'x'))),
        "Overbound executable source is reported, never truncated");
    const auto longIdentity=Exe(L"C:\\"+std::wstring(4100,L'a')+L".exe");
    Check(std::holds_alternative<icon_yarn::Fallback>(integration::MakeIconInput(longIdentity,{})),
        "Overbound UTF8 identity is reported, never salted with a truncated key");
    Check(!integration::AutomaticProposal(icon_yarn::Fallback{icon_yarn::FallbackReason::IconUnavailable}),
        "Typed unavailable icon leaves resolver stable fallback, never a false color");
    const auto proposal=integration::AutomaticProposal(icon_yarn::SampledPalette{0xff769cc0u,0xfff6f0deu,0xffedae49u,
        std::string(icon_yarn::DiamondGlyph(6)),77u});
    Check(proposal && proposal->base_argb==0xff769cc0u && proposal->contrast_argb==0xfff6f0deu &&
        proposal->accent_argb==0xffedae49u && proposal->seed==77u && proposal->glyph==icon_yarn::DiamondGlyph(6),
        "Sampled proposal carries the exact sampled yarns, glyph and seed");
    auto process=applications::ResolveMetadata(applications::PackagedAumid{packageA.Key()},
        applications::ExecutablePath{L"C:\\Private\\App.exe"});
    const auto& metadata=std::get<applications::AppMetadata>(process);
    Check(metadata.ExecutableSource()==L"C:\\Private\\App.exe",
        "Verified standalone package process retains bounded transient full image source");
    auto other=applications::ResolveMetadata(applications::PackagedAumid{packageB.Key()},
        applications::ExecutablePath{L"C:\\Windows\\System32\\ApplicationFrameHost.exe"});
    Check(std::get<applications::AppMetadata>(other).ExecutableSource().empty(),
        "ApplicationFrameHost is never a packaged application's icon source");
    auto zigzag=Configuration{};
    zigzag.design_selection=DesignSelection::shared_zigzag;
    Check(Valid(zigzag) && PerApplication(zigzag.design_selection) &&
        !PerApplication(DesignSelection::plain),"Shared Zigzag is an explicit fourth semantic selection");
    Message message; message.configuration=zigzag;
    Message decoded;
    Check(Decode(Encode(message),decoded) && decoded.configuration==zigzag,
        "Shared Zigzag uses the existing bounded 176-byte appearance prefix");
    zigzag.design_id="finder";
    Check(!Valid(zigzag),"Shared Zigzag cannot carry a parallel manual catalogue selection");
    zigzag.design_id.clear();
    auto tile=settings::MakeAppearance(zigzag);
    Check(tile.chart && tile.chart->semanticId=="automatic-zigzag" && tile.baseArgb==0xff769cc0u &&
        tile.chart->argbCells[0]==icon_yarn::ZigzagContrast(0xff769cc0u) &&
        tile.chart->argbCells[1]==0,"Representative preview uses real two-color generated yarn and base sentinels");
    Check(tile.chart->appearance.flags==48,"Generated motifs retain original defined/sculpted renderer flags");
    Check(!host::MakeAppearance(zigzag).chart,"Host waits for an app before generating Shared Zigzag");
    Configuration byApp;
    byApp.design_selection=DesignSelection::by_app;
    byApp.yarn_argb=0xff112233u;
    const auto example=settings::MakeAppearance(byApp);
    Check(!host::MakeAppearance(byApp).chart && example.chart && example.chart->semanticId=="finder" &&
        example.baseArgb==byApp.yarn_argb,"Only Settings uses a Finder example before app resolution");
    byApp.base_override=true;
    auto finder=byApp;
    finder.design_selection=DesignSelection::original;
    finder.design_id="finder";
    finder.yarn_argb=designs::ws_design_theme_by_id("finder")->base_argb;
    const auto adapted=settings::MakeAppearance(byApp);
    const auto authored=host::MakeAppearance(finder);
    Check(adapted.chart && authored.chart && adapted.baseArgb==byApp.base_override_argb &&
        adapted.chart->argbCells==authored.chart->argbCells,
        "By app preview adapts the original Finder palette from the theme's own base");
}
void Schema3Migration(const std::filesystem::path& root) {
    configuration::Storage storage(root/L"schema3");
    Configuration original;
    original.revision=92; original.design_selection=DesignSelection::by_app;
    original.yarn_argb=0xff112233u; original.stitch_rows=4.5f;
    const auto excluded=Exe(L"C:\\Private\\Disabled.exe");
    applications::EligibilityMutation mutation;
    mutation.edits.emplace_back(applications::SetApplicationPreference{excluded,false});
    original.eligibility=std::get<applications::EligibilityPreferences>(
        original.eligibility.Apply(mutation));
    Check(storage.Save(original)==0,"Prepare isolated framed disk fixture through production writer");
    auto schema3=Bytes(storage.File());
    std::uint32_t frameLength=0;
    for (unsigned i=0;i<4;++i) frameLength|=static_cast<unsigned char>(schema3[12+8+i])<<(8*i);
    std::size_t offset=12+frame_size;
    while (offset<12+frameLength) {
        std::uint32_t tag=0,size=0;
        for (unsigned i=0;i<4;++i) {
            tag|=static_cast<unsigned char>(schema3[offset+i])<<(8*i);
            size|=static_cast<unsigned char>(schema3[offset+4+i])<<(8*i);
        }
        if (tag==6 || tag==8 || tag==9) {
            schema3.erase(schema3.begin()+offset,schema3.begin()+offset+8+size);
            frameLength-=8+size;
        }
        else offset+=8+size;
    }
    schema3.resize(12+frameLength+4);
    Put(schema3,12+8,frameLength); Put(schema3,8,schema3.size());
    Put(schema3,4,3); Put(schema3,12+4,4,2); Put(schema3,12+64,3);
    WriteRecord(storage.File(),schema3);
    const auto unchanged=Bytes(storage.File());
    auto loaded=storage.Load();
    Check(loaded.state==configuration::StorageState::ready && loaded.configuration==original &&
        Bytes(storage.File())==unchanged,"Schema3 protocol4 appearance and exclusions migrate in memory without startup rewrite");
    auto oldWire=Encode(Message{});
    oldWire[4]=std::byte{4};
    Message rejectedWire;
    Check(FrameLength(std::span(oldWire).first(frame_header_size))==0 && !Decode(oldWire,rejectedWire),
        "Protocol4 is not admitted by the live protocol5 endpoint");
    auto bad=unchanged; Put(bad,12+88,3); WriteRecord(storage.File(),bad);
    const auto invalid=Bytes(storage.File());
    Check(storage.Load().state==configuration::StorageState::corrupt && storage.Save({})!=0 &&
        Bytes(storage.File())==invalid,"Old schema cannot acquire new Zigzag semantics by numeric reinterpretation");
    bad=unchanged; Put(bad,4,4); WriteRecord(storage.File(),bad);
    Check(storage.Load().state==configuration::StorageState::corrupt,
        "Outer schema4 cannot disguise a protocol4/schema3 frame");
    bad=unchanged; Put(bad,4,configuration_schema+1); WriteRecord(storage.File(),bad);
    const auto future=Bytes(storage.File());
    Check(storage.Load().state==configuration::StorageState::newer_schema && storage.Save({})!=0 &&
        Bytes(storage.File())==future,"Newer disk schema is preserved until explicit recovery");
    WriteRecord(storage.File(),unchanged);
    auto next=original; ++next.revision; next.design_selection=DesignSelection::shared_zigzag;
    Check(storage.Save(next)==0 && storage.Load().configuration==next && Bytes(storage.File())[4]==configuration_schema,
        "First successful semantic mutation durably upgrades schema3 to current schema");
}
struct Observed {
    std::mutex mutex;
    std::condition_variable wake;
    settings::ConnectionState latest;
    void Add(settings::ConnectionState state) {
        std::lock_guard lock(mutex); latest=std::move(state); wake.notify_all();
    }
    template<class Predicate> settings::ConnectionState Wait(Predicate predicate) {
        std::unique_lock lock(mutex);
        Check(wake.wait_for(lock,std::chrono::seconds(15),[&]{return predicate(latest);}),
            "Actual Settings Session publishes expected real-pipe state");
        return latest;
    }
};
void NativeSessionPersistence(const std::filesystem::path& root) {
    wchar_t executable[32768]{};
    if (!GetModuleFileNameW(nullptr,executable,32768)) throw std::runtime_error("Cannot identify native peer");
    const auto directory=root/L"zigzag-session";
    const auto suffix=L"zigzag-"+std::to_wstring(GetCurrentProcessId());
    configuration::ConfigurationServer server({directory,suffix,executable}); server.Start();
    Observed observed;
    settings::SessionTransport transport;
    transport.exchange=[&](const Message& request,HANDLE) { return configuration::Exchange(server.Endpoint(),executable,request); };
    transport.start_host=[] { return false; };
    settings::Session session({true,directory,suffix},[&](auto state){observed.Add(std::move(state));},transport);
    auto initial=observed.Wait([](const auto& state){return state.connected && !state.pending && state.configuration_authoritative;});
    auto intent=initial.configuration;
    intent.design_selection=DesignSelection::shared_zigzag;
    const auto generation=session.Change(initial,intent);
    auto saved=observed.Wait([&](const auto& state){return !state.pending && state.settled_edit_generation>=generation;});
    Check(saved.status==Status::saved && saved.configuration.revision==1 &&
        saved.configuration.design_selection==DesignSelection::shared_zigzag &&
        configuration::Storage(directory).Load().configuration==saved.configuration,
        "Production Settings Session shared-mode acknowledgment follows the sole writer durable save");
    {
        configuration::Handle lock(CreateFileW(configuration::Storage(directory).File().c_str(),
            GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
        Check(bool(lock),"Inject real replacement failure after committed shared Zigzag");
        auto rejected=saved.configuration; rejected.design_selection=DesignSelection::by_app;
        const auto failedGeneration=session.Change(saved,rejected);
        auto failed=observed.Wait([&](const auto& state){return !state.pending && state.settled_edit_generation>=failedGeneration;});
        Check(failed.status==Status::storage_error && failed.configuration==saved.configuration &&
            server.Snapshot()==saved.configuration,"Failed mode save keeps the acknowledged Zigzag configuration and reports storage failure");
    }
    session.Stop(); server.Stop();
    configuration::ConfigurationServer restart({directory,suffix,executable});
    Check(restart.Snapshot()==saved.configuration,"Native server restart retains distinct shared mode and all manual controls");
    restart.Start();
    Message snapshot; snapshot.client=NewIdentity(); snapshot.request_id=1;
    auto current=configuration::Exchange(restart.Endpoint(),executable,snapshot);
    auto command=current; command.operation=Operation::mutate; command.request_id=2;
    command.configuration.design_selection=DesignSelection::by_app;
    auto changed=configuration::Exchange(restart.Endpoint(),executable,command);
    Check(changed.status==Status::saved && changed.configuration.revision==2 &&
        changed.configuration.design_selection==DesignSelection::by_app &&
        configuration::Exchange(restart.Endpoint(),executable,command)==changed,
        "By App remains distinct after restart; mode mutation retries are durable and idempotent");
    auto stale=command; stale.request_id=3; stale.configuration.design_selection=DesignSelection::shared_zigzag;
    Check(configuration::Exchange(restart.Endpoint(),executable,stale).status==Status::conflict,
        "Stale shared-mode intent cannot overwrite a newer By App commit");
    restart.Stop();
}
void BaseOverride(const std::filesystem::path& root) {
    Configuration chosen;
    chosen.revision=7; chosen.design_selection=DesignSelection::by_app;
    chosen.base_override=true; chosen.base_override_argb=0xfff8d3dfu;
    Check(!Configuration{}.base_override && Configuration{}.base_override_argb==default_base_override_argb &&
        Valid(chosen),"Base override defaults off and an opaque chosen base validates");
    auto translucent=chosen; translucent.base_override_argb=0x7ff8d3dfu;
    Check(!Valid(translucent),"Translucent base override is rejected");
    translucent.base_override=false;
    Check(!Valid(translucent),"A stored but disabled base override must still be opaque");
    Message message; message.configuration=chosen; Message decoded;
    Check(Decode(Encode(message),decoded) && decoded.configuration==chosen,"Base override survives the wire");
    auto wire=Encode(message);
    std::size_t offset=frame_size;
    std::uint32_t tag=0;
    while (offset<wire.size()) {
        tag=0; std::uint32_t size=0;
        for (unsigned i=0;i<4;++i) {
            tag|=std::to_integer<std::uint32_t>(wire[offset+i])<<(8*i);
            size|=std::to_integer<std::uint32_t>(wire[offset+4+i])<<(8*i);
        }
        if (tag==9) break;
        offset+=8+size;
    }
    Check(tag==9,"Base override travels in tagged section 9");
    auto bad=wire; bad[offset+8]=std::byte{2};
    Check(!Decode(bad,decoded),"Base override flag above one is rejected");
    bad=wire; bad.erase(bad.begin()+static_cast<std::ptrdiff_t>(offset),bad.begin()+static_cast<std::ptrdiff_t>(offset+16));
    for (unsigned i=0;i<4;++i) bad[8+i]=std::byte((bad.size()>>(8*i))&255);
    Check(!Decode(bad,decoded),"A current frame without the base override section is rejected");

    configuration::Storage storage(root/L"base-override");
    Check(storage.Save(chosen)==0 && storage.Load().configuration==chosen,"Base override round-trips through storage");
    auto schema6=Bytes(storage.File());
    std::uint32_t frameLength=0;
    for (unsigned i=0;i<4;++i) frameLength|=static_cast<unsigned char>(schema6[12+8+i])<<(8*i);
    offset=12+frame_size;
    while (offset<12+frameLength) {
        std::uint32_t size=0; tag=0;
        for (unsigned i=0;i<4;++i) {
            tag|=static_cast<unsigned char>(schema6[offset+i])<<(8*i);
            size|=static_cast<unsigned char>(schema6[offset+4+i])<<(8*i);
        }
        if (tag==9) {
            schema6.erase(schema6.begin()+static_cast<std::ptrdiff_t>(offset),schema6.begin()+static_cast<std::ptrdiff_t>(offset+8+size));
            frameLength-=8+size;
        }
        else offset+=8+size;
    }
    Put(schema6,12+8,frameLength); Put(schema6,8,schema6.size());
    Put(schema6,4,6); Put(schema6,12+4,7,2); Put(schema6,12+64,6);
    WriteRecord(storage.File(),schema6);
    const auto unchanged=Bytes(storage.File());
    auto expected=chosen; expected.base_override=false; expected.base_override_argb=default_base_override_argb;
    auto loaded=storage.Load();
    Check(loaded.state==configuration::StorageState::ready && loaded.configuration==expected &&
        Bytes(storage.File())==unchanged,"Schema6 files load in memory with the base override off");
    auto mismatched=unchanged; Put(mismatched,12+4,8,2); WriteRecord(storage.File(),mismatched);
    Check(storage.Load().state==configuration::StorageState::corrupt,"Schema6 cannot carry a protocol8 frame");
    WriteRecord(storage.File(),unchanged);
    auto next=expected; ++next.revision; next.base_override=true; next.base_override_argb=0xff1b2a49u;
    Check(storage.Save(next)==0 && storage.Load().configuration==next && Bytes(storage.File())[4]==configuration_schema,
        "First save after a schema6 load writes the current schema with the override");

    Configuration plain; plain.base_override=true; plain.base_override_argb=0xffe86aa0u;
    auto tile=settings::MakeAppearance(plain);
    Check(!tile.chart && tile.baseArgb==0xffe86aa0u,"Plain preview takes the chosen base");
    Configuration original; original.design_selection=DesignSelection::original; original.design_id="finder";
    const auto literal=settings::MakeAppearance(original);
    original.base_override=true; original.base_override_argb=0xffe86aa0u;
    tile=settings::MakeAppearance(original);
    Check(tile.baseArgb==0xffe86aa0u && tile.chart && tile.chart->semanticId=="finder~base-e86aa0" &&
        tile.chart->width==literal.chart->width && tile.chart->height==literal.chart->height &&
        tile.chart->appearance.flags==literal.chart->appearance.flags,"Original preview recolours the authored chart");
    bool structure=true, changed=false;
    for (std::size_t i=0;i<literal.chart->argbCells.size();++i) {
        const bool base=(literal.chart->argbCells[i]>>24)<128;
        structure=structure && base==((tile.chart->argbCells[i]>>24)<128);
        changed=changed || (!base && tile.chart->argbCells[i]!=literal.chart->argbCells[i]);
        for (std::size_t j=0;j<i;++j)
            structure=structure && ((literal.chart->argbCells[i]==literal.chart->argbCells[j])==
                (tile.chart->argbCells[i]==tile.chart->argbCells[j]));
    }
    Check(structure && changed,"Recoloured cells keep base sentinels and which cells share a yarn");
    Configuration zigzag; zigzag.design_selection=DesignSelection::shared_zigzag;
    zigzag.base_override=true; zigzag.base_override_argb=0xfff8d3dfu;
    tile=settings::MakeAppearance(zigzag);
    Check(tile.baseArgb==0xfff8d3dfu && tile.chart && tile.chart->argbCells[0]==icon_yarn::ZigzagContrast(0xfff8d3dfu) &&
        tile.chart->argbCells[1]==0,"Shared Zigzag preview uses the chosen base and its zigzag contrast");
}
}
int RunIconModeTests(const std::filesystem::path& root) {
    checks=0;
    SaltAndPreview();
    Schema3Migration(root);
    BaseOverride(root);
    NativeSessionPersistence(root);
    return static_cast<int>(checks);
}
