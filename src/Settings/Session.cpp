#include "Session.h"
#include <algorithm>

namespace window_sweaters::settings {
using namespace contracts;
namespace {
EditKind KindOf(ConfigurationEdit const& edit) noexcept {
    if (std::holds_alternative<StartupEdit>(edit)) return EditKind::startup;
    if (std::holds_alternative<applications::EligibilityMutation>(edit)) return EditKind::applications;
    if (std::holds_alternative<ImportMutation>(edit)) return EditKind::imports;
    return EditKind::appearance;
}
}
ApplicationsSnapshot DescribeApplications(applications::EligibilityPreferences const& eligibility,
    std::vector<applications::RunningApplicationWindow> const& windows) {
    std::vector<applications::RunningApplicationWindow> current;
    current.reserve(windows.size());
    for (auto const& window:windows)
        current.push_back({applications::TargetToken::FromTarget(window.token.Target(),0).value(),window.metadata});
    auto built=applications::BuildApplicationSnapshot(eligibility,0,current);
    auto snapshot=std::get_if<applications::ApplicationSnapshot>(&built);
    if (!snapshot) throw std::runtime_error("Invalid application snapshot");
    ApplicationsSnapshot described;
    described.default_enabled=eligibility.DefaultEnabled();
    for (auto const& row:snapshot->applications) {
        auto metadata=row.metadata?std::get_if<applications::AppMetadata>(row.metadata.get()):nullptr;
        described.applications.push_back({row.identity,metadata?metadata->DisplayName():L"",row.presence,
            row.enabled,row.explicitPreference,static_cast<std::uint32_t>(row.windowCount),
            static_cast<std::uint32_t>(row.processCount)});
    }
    for (auto const& row:snapshot->unavailableOwners)
        described.unavailable.push_back({static_cast<std::uint32_t>(row.windowCount),row.unavailable});
    return described;
}
Session::Session(configuration::ConfigurationStore& store)
    :store_(store),current_(store.Snapshot()) { ProjectControls(); ProjectApplications(); }
bool Session::Saving(EditKind kind) const noexcept {
    return (kind==EditKind::appearance && unsent_) ||
        std::ranges::any_of(sent_,[&](auto const& sent) { return sent.kind==kind; });
}
void Session::Change(AppearanceSettings const& appearance,Clock::time_point now) {
    if (unsent_) unsent_->after=appearance;
    else unsent_=AppearanceEdit{controls_,appearance};
    due_=now+appearance_delay;
    ProjectControls();
}
void Session::Flush() {
    if (!unsent_) return;
    ConfigurationEdit edit=*std::exchange(unsent_,std::nullopt);
    auto result=store_.Submit(edit);
    sent_.push_back({EditKind::appearance,std::move(edit),std::move(result)});
}
void Session::Submit(ConfigurationEdit edit) {
    Flush();
    auto result=store_.Submit(edit);
    sent_.push_back({KindOf(edit),std::move(edit),std::move(result)});
    ProjectControls(); ProjectApplications();
}
bool Session::Poll(Clock::time_point now) {
    bool changed=false;
    while (!sent_.empty() && sent_.front().result.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        auto result=sent_.front().result.get();
        outcomes_[static_cast<std::size_t>(sent_.front().kind)]={result.status,result.error,std::move(result.import_failure)};
        sent_.pop_front(); changed=true;
    }
    if (unsent_ && now>=due_) { Flush(); changed=true; }
    const bool stale=store_.Version()!=current_.version;
    if (stale) {
        auto next=store_.Snapshot();
        changed=changed || next.health!=current_.health ||
            next.committed.configuration.revision!=Committed().revision;
        current_=std::move(next);
    }
    if (!changed && !stale) return false;
    const auto listed=applications_;
    ProjectControls(); ProjectApplications();
    return changed || applications_!=listed;
}
void Session::ProjectControls() {
    controls_=Committed();
    for (auto const& sent:sent_)
        if (auto appearance=std::get_if<AppearanceEdit>(&sent.edit)) MergeAppearance(controls_,*appearance);
    if (unsent_) MergeAppearance(controls_,*unsent_);
}
void Session::ProjectApplications() {
    auto eligibility=Committed().eligibility;
    for (auto const& sent:sent_)
        if (auto mutation=std::get_if<applications::EligibilityMutation>(&sent.edit)) {
            auto applied=eligibility.Apply(*mutation);
            if (auto next=std::get_if<applications::EligibilityPreferences>(&applied)) eligibility=std::move(*next);
        }
    applications_=DescribeApplications(eligibility,*current_.windows);
}
StartupPreferences::StartupPreferences(Session& session,std::shared_ptr<startup::Backend> backend)
    :session_(session),controller_(backend
        ? std::make_unique<startup::Controller>(std::move(backend))
        : std::make_unique<startup::Controller>()) {}
startup::Submission StartupPreferences::Request(startup::DesiredPreference desired,startup::UserIntent intent) {
    auto submission=controller_->RequestUserChange(desired,intent);
    if (submission.status==startup::SubmissionStatus::Accepted) desired_=desired;
    return submission;
}
std::optional<startup::Completion> StartupPreferences::Poll() {
    controller_->SetSavedPreference(session_.Committed().startup_desired);
    auto completion=controller_->TakeCompletion();
    if (completion && StartupApplied(*completion)) session_.Submit(StartupEdit{desired_});
    return completion;
}
}
