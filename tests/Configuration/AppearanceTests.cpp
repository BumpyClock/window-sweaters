#include "..\..\src\Settings\Preview.h"
#include "..\..\src\Rendering\GpuSnapshot.h"
#include "..\..\src\Configuration\ConfigurationRecord.h"
#include "..\..\src\Configuration\ConfigurationStore.h"
#include "..\..\src\Configuration\Storage.h"
#include "TestSupport.h"
#include <bit>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <limits>
#include <set>
#include <thread>

using namespace window_sweaters;
using namespace window_sweaters::contracts;
using namespace window_sweaters::configuration;
namespace {
int checks=0;
void Check(bool condition,char const* message) {
    ++checks; if (!condition) throw std::runtime_error(message);
}
void Write(std::filesystem::path const& path,std::vector<char> const& bytes) {
    std::ofstream file(path,std::ios::binary|std::ios::trunc);
    file.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
}
Configuration Original(char const* id) {
    Configuration value; value.design_selection=DesignSelection::original; value.design_id=id;
    value.border_width_dip=24.5f; value.stitch_rows=4.5f; value.yarn_argb=0xffe65b7au;
    value.stitch_style=StitchStyle::garter; value.material_style=MaterialStyle::plain;
    return value;
}
void DomainAndFrames() {
    Check(configuration_schema==7 && record_version==8 && record_header_size==176,"Files use schema 7 with record version 8");
    Check(Configuration{}.design_selection==DesignSelection::by_app && Valid(Configuration{}) &&
          settings::MakeAppearance(Configuration{}).chart,"New settings give each app its own design");
    Configuration plain; plain.design_selection=DesignSelection::plain;
    auto defaults=settings::MakeAppearance(plain);
    Check(plain.material_style==MaterialStyle::raised && !defaults.chart &&
          defaults.material==knitting::Material::Raised && defaults.stitch==knitting::Stitch::Stockinette,
          "Plain knit starts as raised stockinette");
    Check(designs::ws_design_theme_count()>0,"Catalogue applications are available");
    std::set<std::string> ids;
    for (std::size_t i=0;i<designs::ws_design_theme_count();++i) {
        auto theme=designs::ws_design_theme_at(i);
        Check(theme && ids.insert(theme->id).second,"Every original theme has a unique stable ID");
        auto value=Original(theme->id);
        Check(Valid(value),"All original IDs validate without relying on catalogue indexes");
        auto recorded=value; recorded.revision=81;
        Configuration decoded;
        Check(DecodeRecord(EncodeRecord(recorded),decoded) && decoded==recorded,"All appearance fields and IDs survive a record round trip");
        auto spec=settings::MakeAppearance(value);
        auto source=designs::ws_design_chart_by_name(theme->chart_name);
        Check(source && spec.chart && spec.chart->semanticId==theme->id &&
              spec.chart->width==source->width && spec.chart->height==source->height &&
              spec.chart->appearance.flags==source->flags,"Original appearance owns the actual authored chart and all flags");
        Check(spec.gauge.rows==4.5f && spec.baseArgb==0xffe65b7au &&
              spec.stitch==knitting::Stitch::Stockinette,"Original chart preserves requested gauge and color with authored stitches");
        bool cells=true;
        for (std::uint32_t y=0;y<source->height;++y)
            for (std::uint32_t x=0;x<source->width;++x) {
                auto expected=designs::ws_design_cell_argb(source,x,y);
                cells=cells && spec.chart->argbCells[std::size_t(y)*source->width+x]==expected;
            }
        Check(cells,"Preview extracts authored cells rather than substituting plain knitting");
    }
    Check(ids.contains("finder") && ids.contains("microsoft-teams") && ids.contains("vs-code"),
          "Persisted IDs include literal original application identities");
    auto invalid=Original("unknown-application");
    Check(!Valid(invalid),"Unrecognized original design is rejected");
    invalid=Original(""); Check(!Valid(invalid),"Original mode requires a stable ID");
    invalid=Original("finder"); invalid.design_id=std::string(64,'a');
    Check(!Valid(invalid),"Overlong design ID is rejected before fixed-buffer writes");
    bool throws=false;
    try { EncodeRecord(invalid); } catch (std::invalid_argument const&) { throws=true; }
    Check(throws,"Encoding cannot truncate an overlong ID");
    invalid=Original("finder"); invalid.design_id.append("\0suffix",7);
    Check(!Valid(invalid),"Embedded NUL cannot alias a known theme");
    for (auto style:{StitchStyle::stockinette,StitchStyle::rib,StitchStyle::garter}) {
        Configuration value; value.design_selection=DesignSelection::plain; value.stitch_style=style;
        Check(Valid(value) && settings::MakeAppearance(value).stitch==static_cast<knitting::Stitch>(style),
              "All plain stitch styles are supported semantic values");
    }
    Configuration bad;
    bad.design_selection=static_cast<DesignSelection>(4); Check(!Valid(bad),"Unsupported selection cannot auto-upgrade");
    bad={}; bad.design_id="finder"; Check(!Valid(bad),"Only an original selection may carry a design ID");
    bad={}; bad.stitch_style=static_cast<StitchStyle>(3); Check(!Valid(bad),"Unsupported stitch is rejected");
    bad={}; bad.material_style=static_cast<MaterialStyle>(2); Check(!Valid(bad),"Unsupported material is rejected");
    bad={}; bad.schema=1; Check(!Valid(bad),"Legacy schema is migrated only at storage boundary");
    bad={}; bad.yarn_argb=0x7f112233; Check(!Valid(bad),"Translucent yarn is rejected rather than silently rendered opaque");
    for (float rows:{1.49f,12.01f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        bad={}; bad.stitch_rows=rows; Check(!Valid(bad),"Invalid gauge is rejected rather than clamped");
    }
    for (float rows:{1.5f,12.f}) { bad={}; bad.stitch_rows=rows; Check(Valid(bad),"Gauge endpoints are valid"); }
    const auto finder=Original("finder"); auto bytes=EncodeRecord(finder);
    Configuration output;
    bytes[108]=std::byte{64}; Check(!DecodeRecord(bytes,output),"Malformed declared design length is rejected");
    bytes=EncodeRecord(finder); bytes[118]=std::byte{'x'}; Check(!DecodeRecord(bytes,output),"Nonzero fixed-ID padding is rejected");
    bytes=EncodeRecord(finder); bytes[112]=std::byte{0}; Check(!DecodeRecord(bytes,output),"Embedded-NUL wire ID is rejected");
    bytes=EncodeRecord(finder); bytes[112]=std::byte{0xff}; Check(!DecodeRecord(bytes,output),"Unsupported UTF-8 ID cannot alias authored ASCII IDs");
    bytes=EncodeRecord(finder); bytes[88]=std::byte{4}; Check(!DecodeRecord(bytes,output),"Unsupported wire design mode is rejected");
    bytes=EncodeRecord(finder); bytes[92]=std::byte{7}; Check(!DecodeRecord(bytes,output),"Unsupported wire stitch is rejected");
    bytes=EncodeRecord(finder); bytes[96]=std::byte{9}; Check(!DecodeRecord(bytes,output),"Unsupported wire material is rejected");
}
void Migration(std::filesystem::path const& root) {
    Storage storage(root/L"migration"); std::filesystem::create_directories(storage.Directory());
    std::vector<char> legacy(32);
    Put(legacy,0,0x31435357,4); Put(legacy,4,1,4); Put(legacy,8,41,8);
    Put(legacy,16,1,4); Put(legacy,20,std::bit_cast<std::uint32_t>(21.5f),4); Checksum(legacy);
    Write(storage.File(),legacy);
    auto expected=Configuration{}; expected.revision=41; expected.paused=true; expected.border_width_dip=21.5f;
    expected.design_selection=DesignSelection::plain;
    Check(storage.Load().state==StorageState::ready && storage.Load().configuration==expected,
          "Schema1 migration retains revision, pause, width and the plain knit it was drawn with");
    Check(storage.Load().configuration.material_style==MaterialStyle::raised,
          "Legacy migration adopts raised material only because schema1 had no material choice");
    Check(Bytes(storage.File())==legacy,"Read-only migration does not rewrite legacy settings");
    {
        ConfigurationStore store(storage.Directory());
        Check(store.Committed().configuration==expected && Bytes(storage.File())==legacy,"Opening an old file does not rewrite it");
        auto next=expected; next.paused=false; next.border_width_dip=31;
        {
            auto held=DenyReplacement(storage.File());
            auto failure=SaveAppearance(store,next);
            Check(failure.status==Status::storage_error && failure.error!=0 && failure.configuration==expected &&
                  Bytes(storage.File())==legacy,"Failed atomic migration preserves legacy bytes and reports the error");
        }
        next.revision=42;
        auto saved=SaveAppearance(store,next);
        Check(saved.status==Status::saved && saved.configuration==next && storage.Load().configuration==next &&
              Bytes(storage.File())[4]==configuration_schema,"The first save writes the current schema");
    }
    auto invalid=legacy; Put(invalid,20,std::bit_cast<std::uint32_t>(65.f),4); Checksum(invalid);
    Write(storage.File(),invalid);
    Check(storage.Load().state==StorageState::corrupt && Bytes(storage.File())==invalid &&
          storage.Save({})!=0,"Invalid old values are preserved, not blanket-upgraded");
    auto future=legacy; Put(future,4,configuration_schema+1,4); Write(storage.File(),future);
    Check(storage.Load().state==StorageState::newer_schema && storage.Save({})!=0 &&
          Bytes(storage.File())==future,"Newer settings remain preserved and require explicit reset");
}
void Transactions(std::filesystem::path const& root) {
    Storage storage(root/L"appearance");
    {
        ConfigurationStore store(storage.Directory());
        auto expected=Original("spotify");
        auto saved=SaveAppearance(store,expected);
        expected.revision=1;
        Check(saved.status==Status::saved && saved.configuration==expected && storage.Load().configuration==expected,
              "Every appearance value is saved");
        auto invalid=expected; invalid.design_id="not-authored";
        Check(SaveAppearance(store,invalid).status==Status::invalid && store.Committed().configuration==expected,
              "An unknown design is rejected without changing the current appearance");
        expected=Original("notes"); expected.stitch_rows=8; expected.yarn_argb=0xff228833;
        Check(SaveAppearance(store,expected).status==Status::saved,"A complete appearance change is saved");
        expected.revision=2;
        store.Stop();
        Check(ConfigurationStore(storage.Directory()).Committed().configuration==expected,
              "Restart retains complete original design, style, gauge and yarn color");
    }
    auto malformed=Bytes(storage.File()); Put(malformed,12+108,64,4); Checksum(malformed);
    Write(storage.File(),malformed);
    Check(storage.Load().state==StorageState::corrupt && storage.Load().configuration==Configuration{},
          "Malformed schema3 appearance ID is rejected to valid recovery defaults, not published");
    malformed=Bytes(storage.File()); Put(malformed,12+108,5,4); malformed[12+112]='x'; Checksum(malformed);
    Write(storage.File(),malformed);
    Check(storage.Load().state==StorageState::corrupt,"Unknown or noncanonical disk ID is rejected even with a correct CRC");
}
configuration::CatalogueSnapshot NoImports() {
    return std::make_shared<const imports::ImportCatalogue>();
}
struct PreviewViews {
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<std::shared_ptr<settings::PreviewResult const>> values;
    void Add(std::shared_ptr<settings::PreviewResult const> value) {
        std::lock_guard lock(mutex); values.push_back(std::move(value)); wake.notify_all();
    }
    std::shared_ptr<settings::PreviewResult const> Wait(std::uint64_t generation) {
        std::unique_lock lock(mutex);
        Check(wake.wait_for(lock,std::chrono::seconds(20),[&] {
            return !values.empty() && values.back()->generation==generation;
        }),"Bounded preview worker publishes latest generation");
        return values.back();
    }
};
void ProductionPreview() {
    PreviewViews views;
    settings::Preview worker([&](auto value){views.Add(std::move(value));});
    knitting::TileCache cache;
    constexpr float band_dip=16,frame_width_dip=384,frame_height_dip=124;
    constexpr std::uint32_t image_width=432,image_height=172;
    rendering::KnitFrameSpec frame; frame.widthDip=frame_width_dip; frame.heightDip=frame_height_dip;
    for (std::size_t i=0;i<designs::ws_design_theme_count();++i) {
        auto theme=designs::ws_design_theme_at(i);
        auto value=Original(theme->id); value.border_width_dip=band_dip; value.stitch_rows=6; value.yarn_argb=theme->base_argb;
        auto generation=worker.Submit(value,NoImports()); auto result=views.Wait(generation);
        Check(result->error.empty() && result->configuration==value && result->image.width==image_width &&
              result->image.height==image_height && result->image.pixels.size()==std::size_t{image_width}*image_height,
              "All original designs render into bounded native BGRA preview pixels on the MTA worker");
        frame.bandDip=band_dip;
        auto tile=settings::MakeAppearance(value); tile.rasterScale=2;
        rendering::GpuSnapshot snapshot;
        auto actual=snapshot.Render(rendering::KnitPreparation::PreparePerimeter(frame,tile,cache));
        Check(actual.pixels==result->image.pixels,"Preview displays the exact production GPU snapshot");
        auto plain=value; plain.design_selection=DesignSelection::plain; plain.design_id.clear();
        auto plain_tile=settings::MakeAppearance(plain); plain_tile.rasterScale=2;
        auto baseline=snapshot.Render(rendering::KnitPreparation::PreparePerimeter(frame,plain_tile,cache));
        Check(baseline.pixels!=result->image.pixels,"Original-design preview is not a fake plain tile");
    }
    worker.Stop();
}
void PreviewCoalescing() {
    PreviewViews views;
    std::mutex mutex; std::condition_variable wake;
    bool entered=false,released=false;
    unsigned renders=0; bool mta=true;
    settings::Preview worker([&](auto value){views.Add(std::move(value));},[&] {
        return settings::Preview::Render{[&](rendering::KnitPerimeter const&) {
            APTTYPE type; APTTYPEQUALIFIER qualifier;
            mta=mta && SUCCEEDED(CoGetApartmentType(&type,&qualifier)) && type==APTTYPE_MTA;
            std::unique_lock lock(mutex);
            if (++renders==1) {
                entered=true; wake.notify_all();
                if (!wake.wait_for(lock,std::chrono::seconds(10),[&]{return released;}))
                    throw std::runtime_error("Preview test gate timed out");
            }
            return knitting::RasterImage{1,1,4,{0xff123456}};
        }};
    });
    worker.Submit(Configuration{},NoImports());
    {
        std::unique_lock lock(mutex);
        Check(wake.wait_for(lock,std::chrono::seconds(10),[&]{return entered;}),"Preview starts bounded first worker job");
    }
    std::uint64_t latest=0; Configuration final;
    for (unsigned i=0;i<70;++i) {
        final=Original(i%2?"finder":"spotify"); final.border_width_dip=2.f+.5f*static_cast<float>(i);
        final.stitch_rows=1.5f+.5f*static_cast<float>(i%22); final.yarn_argb=0xff000000u+i*0x10101u;
        latest=worker.Submit(final,NoImports());
    }
    { std::lock_guard lock(mutex); released=true; wake.notify_all(); }
    auto result=views.Wait(latest); worker.Stop();
    Check(renders==2 && views.values.size()==1 && result->configuration==final && mta,
          "70 color/gauge/width/design changes coalesce to one latest immutable MTA preview without publishing stale work");
}
void PreviewFailureRecovery() {
    PreviewViews views;
    unsigned sessions=0,renders=0;
    settings::Preview worker([&](auto value){views.Add(std::move(value));},[&] {
        const auto session=++sessions;
        return settings::Preview::Render{[&,session](rendering::KnitPerimeter const& perimeter) {
            ++renders;
            if (!perimeter.tile || !perimeter.width || !perimeter.height)
                throw std::runtime_error("Missing prepared preview recipe");
            if (session==1) throw std::runtime_error("Injected snapshot render failure");
            return knitting::RasterImage{1,1,4,{0xff123456}};
        }};
    });
    Configuration configuration;
    const auto failed=views.Wait(worker.Submit(configuration,NoImports()));
    Check(failed->configuration==configuration && failed->error==L"Injected snapshot render failure" &&
        failed->image.pixels.empty(),"Failed snapshot render publishes its current generation as an error");
    configuration.yarn_argb=0xff223344;
    const auto recovered=views.Wait(worker.Submit(configuration,NoImports()));
    Check(recovered->error.empty() && recovered->configuration==configuration &&
        recovered->image.pixels==std::vector<std::uint32_t>{0xff123456} && sessions==2 && renders==2,
        "Next preview request creates a fresh snapshot session after render failure and publishes its pixels");
    const auto reused=views.Wait(worker.Submit(configuration,NoImports()));
    worker.Stop();
    Check(reused->error.empty() && reused->image.pixels==recovered->image.pixels && sessions==2 && renders==3,
        "Successful replacement snapshot session persists for later preview requests");
}
void ProductionSliderBounds() {
    PreviewViews views;
    settings::Preview worker([&](auto value){views.Add(std::move(value));});
    for (float width:{2.f,64.f}) {
        for (float rows:{1.5f,12.f}) {
            for (char const* id:{"","finder","spotify","notes"}) {
                Configuration configuration; configuration.design_selection=DesignSelection::plain;
                if (*id) configuration=Original(id);
                configuration.border_width_dip=width; configuration.stitch_rows=rows;
                configuration.yarn_argb=0xff090df0;
                auto result=views.Wait(worker.Submit(configuration,NoImports()));
                Check(result->error.empty() && result->configuration==configuration &&
                      result->image.width==400+static_cast<unsigned>(2*width) &&
                      result->image.height==140+static_cast<unsigned>(2*width) &&
                      result->image.ByteSize()<=528u*268u*4u,
                      "Small and large slider limits produce bounded real plain/pattern/raised/cuff preview output");
            }
        }
    }
    worker.Stop();
}
}
int RunAppearanceTests(std::filesystem::path const& directory,bool hardware_preview) {
    checks=0;
    DomainAndFrames(); Migration(directory); Transactions(directory);
    auto initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if (FAILED(initialized)) throw std::runtime_error("Cannot initialize production preview test apartment");
    try {
        if (hardware_preview) {
            ProductionPreview();
            ProductionSliderBounds();
        }
        PreviewCoalescing();
        PreviewFailureRecovery();
    }
    catch (...) { CoUninitialize(); throw; }
    CoUninitialize(); return checks;
}
