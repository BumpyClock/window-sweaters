#include "..\..\src\Settings\Session.h"
#include "..\..\src\Configuration\Storage.h"
#include "TestSupport.h"
#include <vector>

using namespace window_sweaters;
using namespace window_sweaters::contracts;
using namespace window_sweaters::configuration;
using namespace window_sweaters::settings;
namespace {
int checks=0;
void Check(bool value,char const* message) { ++checks; if (!value) throw std::runtime_error(message); }
applications::RunningApplicationWindow Window(wchar_t const* path,std::uint32_t pid=50) {
    auto token=applications::TargetToken::FromTarget({100,pid,5000,1},0);
    return {*token,std::make_shared<applications::MetadataResult const>(applications::ResolveMetadata(
        applications::NoPackagedIdentity{},applications::ExecutablePath{path}))};
}
void CommitRules() {
    Configuration current;
    current.revision=41;
    current.startup_desired=startup::DesiredPreference::On;
    current.imports.high_water=7;
    current.imports.selected_id="winter";
    current.eligibility=std::get<applications::EligibilityPreferences>(current.eligibility.Apply({false,true,{}}));
    AppearanceEdit edit{current,current};
    edit.after.border_width_dip=24;
    auto expected=current; expected.revision=42; expected.border_width_dip=24;
    Check(ConfigurationForCommit(current,edit)==expected,"Width edits retain the import, startup and app preferences");
    auto elsewhere=current; elsewhere.paused=true; elsewhere.yarn_argb=0xff112233;
    auto merged=elsewhere; merged.revision=42; merged.border_width_dip=24;
    Check(ConfigurationForCommit(elsewhere,edit)==merged,"An edit made against an older view changes only the fields it touched");
    edit.after.design_selection=DesignSelection::original; edit.after.design_id="finder";
    expected.design_selection=DesignSelection::original; expected.design_id="finder"; expected.imports.selected_id.clear();
    Check(ConfigurationForCommit(current,edit)==expected,"Switching designs leaves the catalogue but clears selection");

    current=expected;
    expected.revision=43; expected.design_selection=DesignSelection::plain; expected.design_id.clear();
    Check(ConfigurationForCommit(current,ImportMutation{SelectPng{"winter"}})==expected,
        "PNG selection clears the original design before catalogue application");
    expected=current; expected.revision=43; expected.startup_desired=startup::DesiredPreference::Off;
    Check(ConfigurationForCommit(current,StartupEdit{startup::DesiredPreference::Off})==expected,"Startup edits preserve all other preferences");
    expected=current; expected.revision=43; expected.paused=true;
    Check(ConfigurationForCommit(current,PauseEdit{true})==expected,"Pause edits preserve all other preferences");
    expected=current; expected.revision=43; expected.eligibility={};
    Check(ConfigurationForCommit(current,applications::EligibilityMutation{true,false,{}})==expected,"App edits preserve all other preferences");
    expected={}; expected.revision=43; expected.startup_desired=startup::DesiredPreference::On; expected.imports.high_water=7;
    Check(ConfigurationForCommit(current,ResetEdit{})==expected,"Reset retains startup and the import revision high-water mark");
    current.revision=UINT64_MAX;
    Check(!ConfigurationForCommit(current,ResetEdit{}),"An exhausted revision cannot wrap on reset");
}
void SliderDragSavesOnce(std::filesystem::path const& directory) {
    ConfigurationStore store(directory/L"session-drag");
    Session session(store);
    const auto start=Session::Clock::now();
    auto next=session.Controls();
    for (unsigned i=0;i<70;++i) {
        next.design_selection=DesignSelection::original; next.design_id=i%2?"notes":"finder";
        next.border_width_dip=2.f+.5f*static_cast<float>(i); next.yarn_argb=0xff000000u+i*0x10101u;
        session.Change(next,start+std::chrono::milliseconds(i*20));
        session.Poll(start+std::chrono::milliseconds(i*20));
        Check(session.Controls()==next && session.Saving(EditKind::appearance),"Controls show each change before it is saved");
    }
    Check(store.Revision()==0,"Nothing is saved while input continues");
    Settle(session);
    next.revision=1;
    Check(session.Committed()==next && session.Controls()==next && !session.Saving() &&
        Storage(directory/L"session-drag").Load().configuration==next,"One drag saves the final appearance once");
}
void TrayPauseDuringDrag(std::filesystem::path const& directory) {
    ConfigurationStore store(directory/L"session-tray");
    Session session(store);
    auto next=session.Controls(); next.border_width_dip=30;
    session.Change(next);
    Check(Save(store,PauseEdit{true}).status==Status::saved,"The tray saves while the window has an unsaved width");
    session.Poll();
    Check(session.Controls().paused && session.Controls().border_width_dip==30,"Controls show both the tray's and the window's change");
    Settle(session);
    Check(session.Committed().paused && session.Committed().border_width_dip==30 && session.Committed().revision==2,
        "Neither change undoes the other");
    session.Submit(PauseEdit{false}); Settle(session);
    next=session.Controls(); next.border_width_dip=31;
    session.Change(next);
    Check(Save(store,PauseEdit{true}).status==Status::saved,"The tray pauses during a drag");
    session.Poll();
    next=session.Controls(); next.border_width_dip=32;
    session.Change(next);
    Check(Save(store,PauseEdit{false}).status==Status::saved,"The tray resumes while the drag continues");
    Settle(session);
    Check(!session.Committed().paused && session.Committed().border_width_dip==32,"A later width change does not undo the tray's resume");
}
void ResumeInWindowAfterTrayPause(std::filesystem::path const& directory) {
    ConfigurationStore store(directory/L"session-resume");
    Session session(store);
    auto next=session.Controls(); next.border_width_dip=30;
    session.Change(next);
    Check(Save(store,PauseEdit{true}).status==Status::saved,"The tray pauses during a drag");
    session.Poll();
    next=session.Controls(); next.paused=false;
    session.Change(next);
    Check(!session.Controls().paused,"The window shows the resume at once");
    Settle(session);
    Check(!session.Committed().paused && session.Committed().border_width_dip==30,"Resuming in the window overrides the tray's pause");
}
void DragBackToOriginal(std::filesystem::path const& directory) {
    ConfigurationStore store(directory/L"session-return");
    Session session(store);
    const auto original=session.Controls();
    auto next=original; next.border_width_dip=40;
    session.Change(next); session.Flush();
    session.Change(original);
    Check(session.Controls().border_width_dip==original.border_width_dip,"Controls follow the slider back");
    Settle(session);
    Check(session.Committed().border_width_dip==original.border_width_dip,"Returning to the original value while the first save runs is saved too");
}
void FailedSaveRevertsControls(std::filesystem::path const& directory) {
    const auto folder=directory/L"session-failure";
    ConfigurationStore store(folder);
    Check(Save(store,PauseEdit{true}).status==Status::saved,"Create the file");
    store.PublishApplications({Window(L"C:\\Fixture\\app.exe")});
    Session session(store);
    const auto committed=session.Committed();
    {
        auto held=DenyReplacement(Storage(folder).File());
        auto next=session.Controls(); next.border_width_dip=50;
        session.Change(next); session.Submit(applications::EligibilityMutation{false,true,{}});
        Check(session.Controls().border_width_dip==50 && !session.Applications().applications[0].enabled,"Controls show unsaved choices");
        Settle(session);
    }
    for (auto kind:{EditKind::appearance,EditKind::applications})
        Check(session.Outcome(kind).status==Status::storage_error && session.Outcome(kind).error,"A failed save reports its error");
    Check(session.Controls()==committed && session.Applications().applications[0].enabled,"Controls return to the saved values");
    session.Submit(PauseEdit{false}); Settle(session);
    Check(session.Outcome(EditKind::appearance).status==Status::saved && !session.Committed().paused,"The next save clears the error");
}
void ApplicationToggles(std::filesystem::path const& directory) {
    ConfigurationStore store(directory/L"session-apps");
    Session session(store);
    store.PublishApplications({Window(L"C:\\Fixture\\app.exe")});
    Check(session.Poll() && session.Applications().applications.size()==1 && session.Applications().applications[0].enabled,
        "A newly running application appears enabled");
    store.PublishApplications({Window(L"C:\\Fixture\\app.exe",51)});
    Check(!session.Poll(),"A replaced window that looks the same is not reported");
    const auto identity=session.Applications().applications[0].identity;
    applications::EligibilityMutation disable; disable.edits.emplace_back(applications::SetApplicationPreference{identity,false});
    session.Submit(disable);
    Check(!session.Applications().applications[0].enabled && session.Applications().applications[0].explicit_preference &&
        session.Saving(EditKind::applications) && !session.Saving(EditKind::imports),"A toggle shows immediately");
    Settle(session);
    Check(!store.Committed().configuration.eligibility.Allows(identity),"The toggle is saved");
    store.PublishApplications({});
    Check(session.Poll() && session.Applications().applications.size()==1 &&
        session.Applications().applications[0].presence==applications::ApplicationPresence::SavedNotRunning,
        "A closed application keeps its saved choice in the list");
    Check(!session.Poll(),"Nothing is reported when nothing changed");
}
void ClosingSavesTheLastEdit(std::filesystem::path const& directory) {
    ConfigurationStore store(directory/L"session-close");
    {
        Session session(store);
        auto next=session.Controls(); next.border_width_dip=44;
        session.Change(next); session.Flush();
    }
    store.Stop();
    Check(store.Committed().configuration.border_width_dip==44,"A change made just before closing is saved");
}
void StartupPreferenceFollowsWindows(std::filesystem::path const& directory) {
    struct FakeOperation final : startup::PendingOperation {
        unsigned cancellations{};
        void Cancel() noexcept override { ++cancellations; }
    };
    struct FakeStartup final : startup::Backend {
        startup::Command command{};
        Callback completion;
        std::shared_ptr<FakeOperation> operation=std::make_shared<FakeOperation>();
        unsigned submissions{};
        std::shared_ptr<startup::PendingOperation> Begin(startup::Command value,Callback callback) override {
            command=value; completion=std::move(callback); ++submissions; return operation;
        }
        void Complete(startup::Result result) { completion(result); }
    };
    const auto folder=directory/L"startup-preference";
    imports::StoredCatalogue empty; empty.revision_high_water=41;
    auto catalogue=std::make_shared<const imports::ImportCatalogue>(
        std::get<imports::ImportCatalogue>(imports::RestoreCatalogue(empty)));
    Configuration initial; initial.border_width_dip=23.f; initial.yarn_argb=0xff234567;
    initial.eligibility=std::get<applications::EligibilityPreferences>(initial.eligibility.Apply({false,true,{}}));
    configuration::DescribeCatalogue(initial.imports,*catalogue);
    Check(Storage(folder).Save(initial,catalogue)==0,"Startup fixture persists nondefault appearance and import revision high water");
    ConfigurationStore store(folder);
    Session session(store);
    auto backend=std::make_shared<FakeStartup>();
    StartupPreferences preferences(session,backend);
    Check(!preferences.Poll() && !backend->submissions,"Opening Settings does not change Windows startup");
    preferences.Read(); backend->Complete({startup::Outcome::Observed,startup::OsState::Disabled});
    Check(preferences.Poll() && !session.Saving(),"Reading the Windows state saves nothing");
    preferences.Request(startup::DesiredPreference::On);
    Check(backend->command==startup::Command::Enable && !session.Saving(),"The preference is not saved before Windows applies it");
    backend->Complete({startup::Outcome::Applied,startup::OsState::Enabled});
    auto applied=preferences.Poll();
    Check(applied && StartupApplied(*applied) && session.Saving(EditKind::startup),"The preference is saved after Windows applies it");
    Settle(session);
    auto expected=initial; expected.revision=1; expected.startup_desired=startup::DesiredPreference::On;
    Check(session.Committed()==expected && Storage(folder).Load().configuration==expected,"Saving startup preserves every other preference");
    for (auto result:{startup::Result{startup::Outcome::BlockedByUser,startup::OsState::DisabledByUser},
        startup::Result{startup::Outcome::BlockedByPolicy,startup::OsState::DisabledByPolicy},
        startup::Result{startup::Outcome::BlockedByPolicy,startup::OsState::EnabledByPolicy},
        startup::Result{startup::Outcome::UnavailableNoPackage,startup::OsState::UnavailableNoPackage}}) {
        preferences.Request(startup::DesiredPreference::Off);
        backend->Complete(result); auto blocked=preferences.Poll();
        Check(blocked && !StartupApplied(*blocked) && blocked->result.state==result.state && !session.Saving(),
            "A change that Windows blocked is never saved");
    }
    {
        auto held=DenyReplacement(Storage(folder).File());
        preferences.Request(startup::DesiredPreference::Off);
        backend->Complete({startup::Outcome::Applied,startup::OsState::Disabled});
        preferences.Poll(); Settle(session);
        Check(session.Outcome(EditKind::startup).status==Status::storage_error && session.Committed()==expected &&
            preferences.Snapshot().lastObservation->result.state==startup::OsState::Disabled,
            "A failed save leaves the saved preference and the Windows state reported separately");
    }
    preferences.Request(startup::DesiredPreference::Off);
    preferences.Stop();
    backend->Complete({startup::Outcome::Applied,startup::OsState::Disabled});
    Check(!preferences.Poll() && preferences.Snapshot().stopped && backend->operation->cancellations && !session.Saving(),
        "Closing Settings cancels the pending request and ignores its late result");
    StartupPreferences closing(session,backend);
    closing.Request(startup::DesiredPreference::Off);
    backend->Complete({startup::Outcome::Applied,startup::OsState::Disabled});
    closing.Stop(); Settle(session);
    Check(session.Committed().startup_desired==startup::DesiredPreference::Off,
        "Closing Settings saves a change that Windows already applied");
}
}
int RunSessionTests(std::filesystem::path const& directory) {
    checks=0;
    CommitRules();
    SliderDragSavesOnce(directory);
    TrayPauseDuringDrag(directory);
    ResumeInWindowAfterTrayPause(directory);
    DragBackToOriginal(directory);
    FailedSaveRevertsControls(directory);
    ApplicationToggles(directory);
    ClosingSavesTheLastEdit(directory);
    StartupPreferenceFollowsWindows(directory);
    return checks;
}
