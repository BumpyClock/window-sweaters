#include "..\..\src\Configuration\ConfigurationStore.h"
#include "..\..\src\Configuration\Storage.h"
#include "TestSupport.h"
#include <fstream>
#include <iostream>
#include <limits>
#include <vector>

using namespace window_sweaters;
using namespace window_sweaters::contracts;
using namespace window_sweaters::configuration;
int RunSessionTests(std::filesystem::path const& directory);
int RunIconModeTests(std::filesystem::path const& directory);
int RunAppearanceTests(std::filesystem::path const& directory,bool hardware_preview);
int RunApplicationConfigurationTests(std::filesystem::path const& directory);
int RunImportsTests(std::filesystem::path const& directory);
int RunRecordTests(std::filesystem::path const& directory);
namespace {
int checks=0;
void Require(bool value,char const* label) {
    ++checks;
    if (!value) throw std::runtime_error(label);
}
void StorageCases(std::filesystem::path const& directory) {
    Storage storage(directory/L"storage");
    auto missing=storage.Load();
    Require(missing.state==StorageState::ready && missing.configuration.border_width_dip==16 &&
            missing.configuration.revision==0 && !missing.configuration.paused &&
            missing.configuration.material_style==MaterialStyle::raised,"Missing storage uses shared raised-stockinette defaults");
    Configuration value; value.revision=42; value.border_width_dip=2; value.paused=true;
    value.material_style=MaterialStyle::plain;
    Require(storage.Save(value)==0,"Atomic first save");
    Require(storage.Load().configuration==value && storage.Load().configuration.material_style==MaterialStyle::plain,
            "Binary semantic settings survive reload without replacing explicit plain material with the raised default");
    value.revision=43; value.border_width_dip=64;
    Require(storage.Save(value)==0 && storage.Load().configuration==value,"Atomic replacement and boundary width");
    auto original=Bytes(storage.File());
    {
        std::ofstream file(storage.File(),std::ios::binary|std::ios::trunc); file<<"corrupt";
    }
    auto corrupt=Bytes(storage.File());
    Require(storage.Load().state==StorageState::corrupt,"Corrupt data is diagnosed");
    Require(storage.Save({})!=0 && Bytes(storage.File())==corrupt,"Corrupt data is never silently overwritten");
    Require(storage.Save({},storage.Load().catalogue,true)==0,"Explicit reset succeeds");
    bool preserved=false;
    for (auto const& entry:std::filesystem::directory_iterator(storage.Directory()))
        if (entry.path().filename().wstring().find(L".preserved.")!=std::wstring::npos &&
            Bytes(entry.path())==corrupt) preserved=true;
    Require(preserved,"Explicit reset retains exact corrupt bytes");
    original[4]=static_cast<char>(configuration_schema+1);
    {
        std::ofstream file(storage.File(),std::ios::binary|std::ios::trunc);
        file.write(original.data(),static_cast<std::streamsize>(original.size()));
    }
    Require(storage.Load().state==StorageState::newer_schema,"Future schema distinguished before parsing");
    Require(storage.Save({})!=0 && Bytes(storage.File())==original,"Future schema preserved");
    Require(storage.Save({},storage.Load().catalogue,true)==0,"Future schema reset is explicit");
    value.border_width_dip=std::numeric_limits<float>::quiet_NaN();
    Require(storage.Save(value)!=0 && storage.Load().configuration.border_width_dip==16,"NaN rejected at disk boundary");
}
void StoreCases(std::filesystem::path const& directory) {
    const auto folder=directory/L"store";
    Storage storage(folder);
    Configuration last;
    {
        ConfigurationStore store(folder);
        const auto initial=store.Committed().configuration;
        Require(store.Snapshot().health==StorageHealth{} && initial==Configuration{} && !std::filesystem::exists(storage.File()),
                "A new store publishes defaults without writing a file");
        const auto version=store.Version();
        auto wider=initial; wider.border_width_dip=24.5f; wider.paused=true;
        auto saved=Save(store,AppearanceEdit{initial,wider});
        wider.revision=1;
        Require(saved.status==Status::saved && saved.configuration==wider && store.Version()>version &&
                store.Committed().configuration==wider && storage.Load().configuration==wider,
                "A saved edit is on disk and committed before it is acknowledged");
        const auto before=Bytes(storage.File());
        {
            auto held=DenyReplacement(storage.File());
            auto failed=Save(store,PauseEdit{false});
            Require(failed.status==Status::storage_error && failed.error && failed.configuration==wider &&
                    store.Committed().configuration==wider && Bytes(storage.File())==before,
                    "A failed write keeps the committed state and the file");
        }
        Require(Save(store,PauseEdit{false}).status==Status::saved,"The next edit succeeds once the file can be replaced");
        const auto invalid=[&](float width) {
            auto next=store.Committed().configuration; next.border_width_dip=width; return SaveAppearance(store,next).status;
        };
        Require(invalid(65)==Status::invalid && invalid(std::numeric_limits<float>::quiet_NaN())==Status::invalid &&
                store.Revision()==2,"Out-of-range values are rejected without a commit");
        std::vector<std::future<EditResult>> edits;
        for (unsigned i=0;i<8;++i) edits.push_back(store.Submit(PauseEdit{i%2==0}));
        store.Stop();
        for (unsigned i=0;i<8;++i) {
            auto result=edits[i].get();
            Require(result.status==Status::saved && result.configuration.revision==3+i && result.configuration.paused==(i%2==0),
                    "Stopping saves every accepted edit in order");
        }
        Require(Save(store,PauseEdit{true}).status==Status::stopped,"A stopped store rejects new edits");
        last=store.Committed().configuration;
    }
    Require(ConfigurationStore(folder).Committed().configuration==last,"A new store loads the last commit");
}
void RecoveryCases(std::filesystem::path const& directory,bool newer) {
    const auto folder=directory/(newer?L"store-newer":L"store-corrupt");
    std::filesystem::create_directories(folder);
    std::vector<char> original{'k','e','e','p',' ','m','e'};
    if (newer) { original.assign(12,0); Put(original,0,0x31435357); Put(original,4,configuration_schema+1); Put(original,8,12); }
    {
        std::ofstream file(folder/L"configuration.bin",std::ios::binary);
        file.write(original.data(),static_cast<std::streamsize>(original.size()));
    }
    ConfigurationStore store(folder);
    Require(store.Snapshot().health.status==Status::recovery_required && Save(store,PauseEdit{true}).status==Status::recovery_required &&
            Bytes(folder/L"configuration.bin")==original,"An unreadable file is reported and never overwritten by an edit");
    auto reset=Save(store,ResetEdit{});
    Require(reset.status==Status::saved && reset.configuration.revision==1 && reset.configuration.border_width_dip==16 &&
            store.Snapshot().health==StorageHealth{} && Save(store,PauseEdit{true}).status==Status::saved,
            "An explicit reset restores defaults and normal saving");
    bool preserved=false;
    for (auto const& entry:std::filesystem::directory_iterator(folder))
        if (entry.path().filename().wstring().find(L".preserved.")!=std::wstring::npos && Bytes(entry.path())==original) preserved=true;
    Require(preserved,"Reset keeps a copy of the original file");
}
}
int wmain(int argc,wchar_t** argv) {
    auto directory=std::filesystem::current_path()/L"tests"/L"Configuration"/
        (L".run-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    try {
        const auto suite=argc==2?std::wstring_view(argv[1]):std::wstring_view{};
        if (suite==L"--session-only")
            checks+=RunSessionTests(directory);
        else if (suite==L"--appearance-only")
            checks+=RunAppearanceTests(directory,true);
        else if (suite==L"--apps-only")
            checks+=RunApplicationConfigurationTests(directory);
        else if (suite==L"--icon-mode-only")
            checks+=RunIconModeTests(directory);
        else if (suite==L"--imports-only")
            checks+=RunImportsTests(directory);
        else if (suite==L"--record-only")
            checks+=RunRecordTests(directory);
        else if (argc==1 || suite==L"--cpu-only") {
            StorageCases(directory); StoreCases(directory); RecoveryCases(directory,false); RecoveryCases(directory,true);
            checks+=RunSessionTests(directory);
            checks+=RunAppearanceTests(directory,suite!=L"--cpu-only");
            checks+=RunApplicationConfigurationTests(directory);
            checks+=RunIconModeTests(directory);
            checks+=RunImportsTests(directory);
            checks+=RunRecordTests(directory);
        } else {
            std::cerr<<"Expected one test selector or no arguments. Use --cpu-only to skip hardware previews.\n";
            return 2;
        }
        std::filesystem::remove_all(directory);
        std::cout<<"PASS "<<checks<<" configuration assertions\n"; return 0;
    } catch (std::exception const& error) {
        std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" assertions\n";
        std::filesystem::remove_all(directory); return 1;
    }
}
