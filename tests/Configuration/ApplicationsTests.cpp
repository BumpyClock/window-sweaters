#include "..\..\src\Configuration\ConfigurationRecord.h"
#include "..\..\src\Configuration\ConfigurationStore.h"
#include "..\..\src\Configuration\Storage.h"
#include "..\..\src\Settings\AppsPresentation.h"
#include "TestSupport.h"
#include <algorithm>
#include <bit>
#include <fstream>
#include <set>

using namespace window_sweaters;
using namespace window_sweaters::contracts;
using namespace window_sweaters::configuration;
using applications::EligibilityMutation;
namespace {
int checks{};
void Check(bool value,char const* label) { ++checks; if (!value) throw std::runtime_error(label); }
void Write(std::filesystem::path const& path,std::vector<char> bytes) {
    Checksum(bytes);
    std::ofstream output(path,std::ios::binary|std::ios::trunc);
    output.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
}
applications::AppIdentity Path(wchar_t const* text) {
    auto identity=applications::AppIdentity::FromExecutablePath(text);
    if (!identity) throw std::runtime_error("Invalid test identity");
    return *identity;
}
applications::RunningApplicationWindow Window(std::uintptr_t hwnd,std::uint32_t pid,std::uint64_t birth,
    std::uint64_t generation,wchar_t const* path,std::optional<std::wstring> aumid={}) {
    auto token=applications::TargetToken::FromTarget({hwnd,pid,birth,generation},0);
    if (!token) throw std::runtime_error("Invalid test lifetime");
    auto process=applications::ResolveMetadata(applications::NoPackagedIdentity{},applications::ExecutablePath{path});
    applications::PackagedIdentityQuery window_id=aumid?applications::PackagedIdentityQuery{applications::PackagedAumid{*aumid}}:
        applications::PackagedIdentityQuery{applications::NoPackagedIdentity{}};
    auto metadata=applications::ResolveWindowOwnerMetadata(window_id,process);
    return {*token,std::make_shared<applications::MetadataResult const>(std::move(metadata))};
}
ApplicationsSnapshot Listed(ConfigurationStore const& store) {
    const auto snapshot=store.Snapshot();
    return settings::DescribeApplications(snapshot.committed.configuration.eligibility,*snapshot.windows);
}
void MigrationAndBounds(std::filesystem::path const& root) {
    Storage storage(root/L"apps-migration"); std::filesystem::create_directories(storage.Directory());
    std::vector<char> old(120);
    Put(old,0,0x31435357); Put(old,4,2); Put(old,8,72,8); Put(old,16,1);
    Put(old,20,std::bit_cast<std::uint32_t>(25.5f)); Put(old,24,1); Put(old,28,2); Put(old,32,0);
    Put(old,36,std::bit_cast<std::uint32_t>(8.5f)); Put(old,40,0xff228833); Put(old,44,7);
    std::copy_n("spotify",7,old.begin()+48); Write(storage.File(),old);
    auto original=Bytes(storage.File()); auto loaded=storage.Load();
    Check(loaded.state==StorageState::ready && loaded.configuration.schema==configuration_schema &&
        loaded.configuration.revision==72 && loaded.configuration.paused && loaded.configuration.border_width_dip==25.5f &&
        loaded.configuration.design_id=="spotify" && loaded.configuration.stitch_style==StitchStyle::garter &&
        loaded.configuration.material_style==MaterialStyle::plain && loaded.configuration.stitch_rows==8.5f &&
        loaded.configuration.yarn_argb==0xff228833,"Schema2 migration preserves every appearance value");
    Check(loaded.configuration.eligibility.DefaultEnabled() && loaded.configuration.eligibility.Exceptions().empty() &&
        Bytes(storage.File())==original,"Schema2 migration is read-only default-on with empty exceptions");
    EditResult saved;
    {
        ConfigurationStore store(storage.Directory());
        {
            auto held=DenyReplacement(storage.File());
            auto failed=Save(store,EligibilityMutation{false,true,{}});
            Check(failed.status==Status::storage_error && store.Committed().configuration==loaded.configuration &&
                Bytes(storage.File())==original,"Failed schema2 eligibility migration preserves appearance and preferences");
        }
        saved=Save(store,EligibilityMutation{false,true,{}});
        Check(saved.status==Status::saved && saved.configuration.revision==73 &&
            !storage.Load().configuration.eligibility.DefaultEnabled(),"The first eligibility edit writes the current schema");
    }
    Configuration decoded; auto encoded=EncodeRecord(saved.configuration);
    Check(DecodeRecord(encoded,decoded) && decoded==saved.configuration,"Bounded preference payload round-trip");
    for (std::size_t count=0;count<encoded.size();++count)
        Check(!DecodeRecord(std::span(encoded).first(count),decoded),"Every truncated record is rejected");
    auto malformed=encoded; malformed.push_back(std::byte{});
    Check(!DecodeRecord(malformed,decoded),"Trailing record bytes are rejected");
    malformed=encoded; malformed[176]=std::byte{99};
    Check(!DecodeRecord(malformed,decoded),"Unknown tagged extension cannot invent unsupported feature");
    malformed=encoded; malformed[180]=std::byte{255}; malformed[181]=std::byte{255};
    Check(!DecodeRecord(malformed,decoded),"Oversized section rejected before allocation");
    malformed=encoded; malformed[184]=std::byte{2};
    Check(!DecodeRecord(malformed,decoded),"Non-boolean persisted preference rejected");
    EligibilityMutation duplicate;
    auto identity=Path(L"C:\\Apps\\player.exe");
    duplicate.edits={applications::SetApplicationPreference{identity,true},
        applications::RemoveApplicationPreference{identity}};
    Check(!ConfigurationForCommit({},duplicate),"Duplicate identity edits are rejected");
    EligibilityMutation many;
    for (unsigned i=0;i<40;++i) {
        auto key=L"C:\\"+std::wstring(8000,L'x')+std::to_wstring(i)+L".exe";
        many.edits.emplace_back(applications::SetApplicationPreference{
            *applications::AppIdentity::FromExecutablePath(key),true});
    }
    auto excessive=std::get<applications::EligibilityPreferences>(applications::EligibilityPreferences{}.Apply(many));
    Check(!BoundedPreferences(excessive),"Aggregate identity bytes bounded independently from count");
    auto invalid=saved.configuration; invalid.eligibility=excessive;
    Check(!Valid(invalid) && storage.Save(invalid)!=0,"Aggregate identity budget enforced at durable boundary");
}
void RunningApplications(std::filesystem::path const& root) {
    const auto directory=root/L"apps-store";
    Storage storage(directory);
    const auto path=Path(L"C:\\One\\player.exe");
    EligibilityMutation toggle; toggle.edits.emplace_back(applications::SetApplicationPreference{path,true});
    {
        ConfigurationStore store(directory);
        auto all_off=Save(store,EligibilityMutation{false,true,{}});
        Check(all_off.status==Status::saved && all_off.configuration.revision==1 &&
            !all_off.configuration.eligibility.DefaultEnabled(),"All-off is saved");
        auto a=Window(11,10,100,1,L"C:\\One\\player.exe");
        auto a2=Window(12,10,100,2,L"C:\\One\\player.exe");
        auto b=Window(13,11,101,3,L"C:\\Two\\player.exe");
        store.PublishApplications({a,a2,b});
        auto running=Listed(store);
        Check(store.Revision()==1 && running.applications.size()==2 &&
            !running.applications[0].enabled && !running.applications[1].enabled &&
            running.applications[0].window_count==2,"Disabled running owners and multiple windows stay in the list");
        auto version=store.Version();
        store.PublishApplications({a,b});
        Check(store.Revision()==1 && store.Version()>version && Listed(store).applications[0].window_count==1,
            "A changed window count is announced without a configuration commit");
        const auto before_replacement=Listed(store);
        store.PublishApplications({Window(11,20,300,4,L"C:\\One\\player.exe"),b});
        Check(Listed(store)==before_replacement,"A replaced window that looks the same leaves the list unchanged");
        version=store.Version();

        auto enabled=Save(store,toggle);
        auto listed=Listed(store);
        Check(enabled.status==Status::saved && store.Version()>version && listed.applications[0].enabled &&
            listed.applications[0].explicit_preference && !listed.applications[1].enabled,
            "Same basename different paths never share a saved toggle");
        const auto before=Bytes(storage.File());
        {
            auto held=DenyReplacement(storage.File());
            auto failed=Save(store,EligibilityMutation{true,true,{}});
            Check(failed.status==Status::storage_error && failed.configuration==enabled.configuration &&
                Bytes(storage.File())==before && Listed(store)==listed,"A failed eligibility save changes nothing");
        }
        auto wider=enabled.configuration; wider.border_width_dip=27;
        auto appearance=SaveAppearance(store,wider);
        Check(appearance.status==Status::saved && appearance.configuration.border_width_dip==27 &&
            appearance.configuration.eligibility==enabled.configuration.eligibility,"Appearance edits leave eligibility alone");
        store.PublishApplications({b});
        auto closed=Listed(store);
        Check(closed.applications.size()==2 &&
            closed.applications[1].presence==applications::ApplicationPresence::SavedNotRunning &&
            closed.applications[1].enabled && closed.applications[1].display_name.empty(),"Saved non-running exception remains visible without fabricated metadata");
        store.PublishApplications({Window(11,15,200,4,L"C:\\One\\player.exe"),
            Window(14,16,201,5,L"C:\\New\\future.exe"),
            Window(15,17,202,6,L"C:\\Windows\\System32\\ApplicationFrameHost.exe",L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"),
            Window(16,17,202,7,L"C:\\Windows\\System32\\ApplicationFrameHost.exe",L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App"),
            Window(17,18,203,8,L"C:\\Windows\\System32\\ApplicationFrameHost.exe")});
        auto owners=Listed(store);
        Check(owners.applications.size()==4 && owners.unavailable.size()==1,
            "Hosted AUMIDs remain separate and unverified frame host is a non-editable diagnostic");
        for (auto const& row:owners.applications)
            Check(row.enabled==(row.identity==path),"Relaunch and HWND/PID reuse retain only the stable identity choice");
        auto default_changed=Save(store,EligibilityMutation{true,false,{}});
        Check(default_changed.status==Status::saved && default_changed.configuration.eligibility.Exceptions().size()==1,
            "Default-only edit preserves explicit choices");
        auto cleared=Save(store,EligibilityMutation{false,true,{}});
        Check(cleared.status==Status::saved && cleared.configuration.eligibility.Exceptions().empty(),
            "All-off clears explicit exceptions in the same commit");
        EligibilityMutation remove; remove.edits.emplace_back(applications::RemoveApplicationPreference{path});
        Check(Save(store,toggle).status==Status::saved &&
            Save(store,remove).configuration.eligibility.Exceptions().empty(),"Remove saved choice restores the current default");
    }
    ConfigurationStore restarted(directory);
    auto after=restarted.Committed().configuration;
    Check(!after.eligibility.DefaultEnabled() && after.eligibility.Exceptions().empty() && after.border_width_dip==27,
        "Restart loads all-off and preserves appearance");
}
void PresentationContracts() {
    Check(!settings::ApplicationPresentationReady(false,false,0,0) &&
        !settings::ApplicationPresentationReady(true,false,660,920) &&
        !settings::ApplicationPresentationReady(false,true,660,920) &&
        !settings::ApplicationPresentationReady(true,true,0,920),
        "First native Apps snapshot cannot touch focus or viewport before Loaded, attached XamlRoot and measured layout");
    Check(settings::ApplicationPresentationReady(true,true,660,920),
        "Attached measured native layout admits retained Apps presentation");
    auto a=Path(L"C:\\One\\app.exe"),b=Path(L"C:\\Two\\app.exe");
    ApplicationRow rowA{a,L"app.exe",applications::ApplicationPresence::Running,false,false,1,1};
    ApplicationRow rowB{b,L"app.exe",applications::ApplicationPresence::Running,true,false,2,1};
    std::vector<applications::AppIdentity> keys{a,b};
    std::vector<ApplicationRow> rows{rowA,rowB};
    Check(settings::ReconcileApplicationItems(keys,rows).empty(),"Unchanged host observation retains native item/control instances");
    rows[0].enabled=true; rows[0].explicit_preference=true;
    Check(settings::ReconcileApplicationItems(keys,rows).empty(),
        "All-off app toggle draft and added Remove saved choice do not replace focused row or touch items collection");
    rows[0].window_count=4; rows[0].process_count=3; rows[0].display_name=L"refreshed app";
    Check(settings::ReconcileApplicationItems(keys,rows).empty(),"Snapshot metadata/count refresh retains keyed app controls");
    rows[0].identity=Path(L"C:\\one\\app.exe");
    Check(settings::ReconcileApplicationItems(keys,rows).empty(),"Ordinal-equal stable identity retains app-toggle instance");
    auto saved=rows[0]; saved.presence=applications::ApplicationPresence::SavedNotRunning;
    saved.display_name.clear(); saved.window_count=0; saved.process_count=0;
    rows={rowB,saved};
    auto edits=settings::ReconcileApplicationItems(keys,rows);
    Check(edits.size()==1 && edits[0].change==settings::AppItemChange::move &&
        edits[0].index==1 && edits[0].destination==0,"Running-to-saved ordering moves retained item without recreating identity-keyed control");
    std::vector<unsigned> controls{17,29};
    auto focused=controls[0];
    for (auto edit:edits) {
        auto retained=controls[edit.index]; controls.erase(controls.begin()+edit.index);
        controls.insert(controls.begin()+edit.destination,retained);
    }
    Check(controls[1]==focused,"Production keyed move plan retains focused control token");
    Check(settings::FocusAfterApplicationUpdate(settings::AppFocusControl::remove_choice,true,true)==
        settings::AppFocusControl::remove_choice,
        "Retained row move preserves exact focused Remove saved choice subcontrol, not its toggle");
    Check(settings::FocusAfterApplicationUpdate(settings::AppFocusControl::toggle,true,true)==
        settings::AppFocusControl::toggle,
        "Adding a saved-choice button preserves focused application toggle");
    Check(settings::FocusAfterApplicationUpdate(settings::AppFocusControl::remove_choice,true,false)==
        settings::AppFocusControl::toggle,
        "Only collapsed focused Remove saved choice falls back to the same owner's toggle");
    Check(settings::FocusAfterApplicationUpdate(settings::AppFocusControl::remove_choice,false,false)==
        settings::AppFocusControl::defaults &&
        settings::FocusAfterApplicationUpdate(settings::AppFocusControl::toggle,false,false)==
        settings::AppFocusControl::defaults,
        "Only disappearing focused owner falls back to Apps default control");
    Check(settings::PreservedViewportOffset(0,244)==0 && settings::PreservedViewportOffset(244,500)==244,
        "Native viewport restore policy retains exact user offset when a saved-choice button changes layout");
    Check(settings::PreservedViewportOffset(244,120)==120 && settings::PreservedViewportOffset(244,0)==0,
        "Native viewport restore clamps only when removed content reduces available scroll extent");
    {
        using Kind=settings::RulesDraft::Kind;
        Check(settings::RulesDraft::KindOf(contracts::SetRulesText{})==Kind::save_text &&
            settings::RulesDraft::KindOf(contracts::ReadRulesFile{})==Kind::read_file &&
            settings::RulesDraft::KindOf(contracts::SelectPng{})==Kind::other &&
            settings::RulesDraft::KindOf(contracts::RemovePng{})==Kind::other,
            "Only rules mutations are classified as rules-document mutations");
        settings::RulesDraft draft;
        draft.Edit(); draft.Begin(Kind::other); draft.Settle(true);
        Check(draft.Dirty(),"Successful chart, selection or app-color mutation preserves unsaved rules text");
        draft.Begin(Kind::save_text); draft.Settle(false);
        Check(draft.Dirty(),"Rejected rules save retains unsaved rules text");
        draft.Begin(Kind::save_text); draft.Settle(true);
        Check(!draft.Dirty(),"Saved SetRulesText settles the rules draft");
        draft.Edit(); draft.Begin(Kind::save_text); draft.Edit(); draft.Settle(true);
        Check(draft.Dirty(),"Newer rules edit survives an older rules-save acknowledgment");
        draft.Begin(Kind::read_file); draft.Settle(true);
        Check(!draft.Dirty(),"Saved explicit rules-file import replaces the rules draft");
        draft.Edit(); draft.Settle(true);
        Check(draft.Dirty(),"Settlement without a queued rules mutation cannot clear the draft");
    }
    {
        using Kind=settings::ChartMutation;
        using Settle=settings::ChartSettle;
        auto actions=settings::ChartActions({.editable=true,.chosen_known=false,.chosen_is_active=false,.manual_chart_active=false});
        Check(!actions.use_chart && !actions.manage_chart && !actions.clear_chart,
            "Placeholder choice cannot queue Use selected chart, replace or remove");
        actions=settings::ChartActions({.editable=true,.chosen_known=true,.chosen_is_active=false,.manual_chart_active=false});
        Check(actions.use_chart && actions.manage_chart && !actions.clear_chart,
            "A known chosen chart enables Use selected chart without exposing Clear imported chart");
        actions=settings::ChartActions({.editable=true,.chosen_known=true,.chosen_is_active=true,.manual_chart_active=true});
        Check(!actions.use_chart && actions.clear_chart,
            "An already active chart needs no Use selected chart and keeps explicit Clear imported chart");
        actions=settings::ChartActions({.editable=false,.chosen_known=true,.chosen_is_active=false,.manual_chart_active=true});
        Check(!actions.use_chart && !actions.manage_chart && !actions.clear_chart,
            "Pending or unauthoritative state disables every chart action");
        auto chart=[](char const* id,char const* name) { return contracts::ChartMetadata{id,name,"h",1,2,2}; };
        std::vector<contracts::ChartMetadata> before{chart("old","old")},after{chart("old","old"),chart("new","personal-cu")};
        Check(settings::ClassifyChartMutation(contracts::SelectPng{})==Kind::clear &&
            settings::ClassifyChartMutation(contracts::SelectPng{"new"})==Kind::select &&
            settings::ClassifyChartMutation(contracts::AddPng{})==Kind::add &&
            settings::ClassifyChartMutation(contracts::RemovePng{})==Kind::remove &&
            settings::ClassifyChartMutation(contracts::SetRulesText{})==Kind::none,
            "Empty SelectPng is the explicit clear action and no other mutation is a chart selection");
        Check(settings::ChartToHighlight(Kind::add,"personal-cu","",before,after,Settle::saved)=="new",
            "Acknowledged AddPng highlights the added asset by its exact ack identity");
        Check(settings::ChartToHighlight(Kind::add,"renamed","",before,after,Settle::saved)=="new",
            "A single newly acknowledged asset is highlighted even if the host normalized its name");
        Check(settings::ChartToHighlight(Kind::add,"personal-cu","",before,after,Settle::superseded).empty(),
            "A newer user combo choice is never replaced by the add highlight");
        Check(settings::ChartToHighlight(Kind::add,"personal-cu","",before,after,Settle::failed).empty() &&
            settings::ChartToHighlight(Kind::select,"","new",before,after,Settle::saved).empty() &&
            settings::ChartToHighlight(Kind::clear,"","",before,after,Settle::saved).empty(),
            "Highlight never follows a rejected add or an explicit select or clear");
        Check(settings::ChartToHighlight(Kind::replace,"","old",before,after,Settle::saved)=="old" &&
            settings::ChartToHighlight(Kind::replace,"","gone",before,after,Settle::saved).empty(),
            "Acknowledged ReplacePng highlights only an asset still present");
    }
    rows={rowA}; edits=settings::ReconcileApplicationItems(keys,rows);
    Check(edits.size()==1 && edits[0].change==settings::AppItemChange::remove && edits[0].index==1,
        "Removing another saved choice cannot reconstruct the surviving focused app row");
    rows={rowB,rowA}; edits=settings::ReconcileApplicationItems({a},rows);
    Check(edits.size()==1 && edits[0].change==settings::AppItemChange::insert && edits[0].index==0,
        "New owner inserts only its native row while retaining existing control identity");
    {
        std::vector<ApplicationRow> many; std::vector<applications::AppIdentity> order;
        for (unsigned i=0;i<64;++i) {
            many.push_back({Path((L"C:\\Many\\app"+std::to_wstring(i)+L".exe").c_str()),L"app",applications::ApplicationPresence::Running,
                true,false,1,1});
            order.push_back(many.back().identity);
        }
        Check(settings::ReconcileApplicationItems(order,many).empty(),"Matching identity order skips reconciliation");
        std::reverse(many.begin(),many.end()); many.erase(many.begin()+10); many.push_back(rowA);
        auto plan=settings::ReconcileApplicationItems(order,many);
        std::set<applications::AppIdentity> rowControls;
        for (auto const& row:many) rowControls.insert(row.identity);
        for (auto const& identity:order) rowControls.insert(identity);
        for (auto edit:plan) {
            if (edit.change==settings::AppItemChange::remove) {
                rowControls.erase(order[edit.index]); order.erase(order.begin()+edit.index);
            } else if (edit.change==settings::AppItemChange::insert) order.insert(order.begin()+edit.index,many[edit.index].identity);
            else { auto moved=order[edit.index]; order.erase(order.begin()+edit.index); order.insert(order.begin()+edit.destination,moved); }
        }
        bool same=order.size()==many.size();
        for (std::size_t i=0;same && i<order.size();++i) same=order[i]==many[i].identity;
        Check(same,"Reorder, removal and insertion plan converges to the desired identity order");
        same=rowControls.size()==many.size();
        for (std::size_t i=0;same && i<many.size();++i) same=rowControls.contains(many[i].identity);
        Check(same,"Remove edits alone retire exactly the keyed controls absent from the snapshot");
    }
    const Configuration shown;
    auto changed=shown; changed.revision=1;
    changed.eligibility=std::get<applications::EligibilityPreferences>(changed.eligibility.Apply({false,true,{}}));
    Check(SameAppearance(changed,shown),"Eligibility changes leave appearance controls alone");
    changed.startup_desired=startup::DesiredPreference::On;
    Check(SameAppearance(changed,shown),"Startup changes leave appearance controls alone");
    changed.border_width_dip=24;
    Check(!SameAppearance(changed,shown),"A width change updates the appearance controls");
    changed=shown; changed.design_selection=DesignSelection::original; changed.design_id="spotify";
    Check(!SameAppearance(changed,shown),"A design change updates the selection and preview");
    changed=shown; changed.base_override=true;
    Check(!SameAppearance(changed,shown),"Enabling the base override refreshes the preview");
    changed=shown; ++changed.imports.high_water;
    Check(!SameAppearance(changed,shown),"Updated imports invalidate the saved preview");
}
void EligibilityEpochs(std::filesystem::path const& root) {
    ConfigurationStore store(root/L"apps-epochs");
    auto a=Window(51,51,5100,1,L"C:\\One\\app.exe");
    auto b=Window(52,52,5200,2,L"C:\\Two\\app.exe");
    store.PublishApplications({a,b});
    auto a_id=std::get<applications::AppMetadata>(*a.metadata).Identity();
    auto b_id=std::get<applications::AppMetadata>(*b.metadata).Identity();
    auto a_epoch=store.EligibilityRevision(a_id),b_epoch=store.EligibilityRevision(b_id);
    EligibilityMutation mutation;
    mutation.edits.emplace_back(applications::SetApplicationPreference{a_id,false});
    auto disabled=Save(store,mutation);
    Check(disabled.status==Status::saved && store.EligibilityRevision(a_id)>a_epoch &&
        store.EligibilityRevision(b_id)==b_epoch,"Durable app-only commit advances only affected live identity epoch");
    mutation.edits={applications::SetApplicationPreference{a_id,true}};
    auto enabled=Save(store,mutation);
    Check(enabled.status==Status::saved && enabled.configuration.eligibility.Allows(a_id) &&
        store.EligibilityRevision(a_id)==2 && store.EligibilityRevision(b_id)==b_epoch,
        "Disable/re-enable between host observations remains fenced despite equal final enabledness");
    auto default_off=Save(store,EligibilityMutation{false,false,{}});
    Check(default_off.status==Status::saved && store.EligibilityRevision(a_id)==2 &&
        store.EligibilityRevision(b_id)==3,"Default-only preserves explicit owner epoch and advances default-controlled owner");
    auto off=Save(store,EligibilityMutation{false,true,{}});
    Check(off.status==Status::saved && store.EligibilityRevision(a_id)==4 &&
        store.EligibilityRevision(b_id)==3,"All-off clearing advances only identities whose effective decision changed");
    store.PublishApplications({b});
    mutation.edits={applications::SetApplicationPreference{a_id,true}};
    auto future=Save(store,mutation);
    store.PublishApplications({Window(53,53,5300,3,L"C:\\One\\app.exe"),b});
    Check(future.status==Status::saved && store.EligibilityRevision(a_id)==5 &&
        store.EligibilityRevision(b_id)==3,"New owner pins a current epoch without resurrecting retired window work");
}
}
int RunApplicationConfigurationTests(std::filesystem::path const& root) {
    checks=0; MigrationAndBounds(root); RunningApplications(root); PresentationContracts();
    EligibilityEpochs(root); return checks;
}
