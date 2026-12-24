#pragma once
#include "..\Configuration\ConfigurationStore.h"
#include <chrono>
#include <array>
#include <deque>
#include <memory>
#include <optional>

namespace window_sweaters::settings {
enum class EditKind { appearance, startup, applications, imports };
struct EditOutcome {
    configuration::Status status=configuration::Status::saved;
    DWORD error=ERROR_SUCCESS;
    contracts::ImportFailure import_failure;
};
contracts::ApplicationsSnapshot DescribeApplications(applications::EligibilityPreferences const& eligibility,
    std::vector<applications::RunningApplicationWindow> const& windows);
// Owned and used by one thread, which calls Poll regularly.
class Session {
public:
    using Clock=std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds appearance_delay{150};
    explicit Session(configuration::ConfigurationStore& store);
    bool Poll(Clock::time_point now=Clock::now());
    void Change(contracts::AppearanceSettings const& appearance,Clock::time_point now=Clock::now());
    void Submit(contracts::ConfigurationEdit edit);
    void Flush();
    configuration::StorageHealth const& Health() const noexcept { return current_.health; }
    contracts::Configuration const& Committed() const noexcept { return current_.committed.configuration; }
    configuration::CatalogueSnapshot const& Catalogue() const noexcept { return current_.committed.catalogue; }
    contracts::Configuration const& Controls() const noexcept { return controls_; }
    contracts::ApplicationsSnapshot const& Applications() const noexcept { return applications_; }
    bool Saving(EditKind kind) const noexcept;
    bool Saving() const noexcept { return unsent_ || !sent_.empty(); }
    EditOutcome const& Outcome(EditKind kind) const noexcept { return outcomes_[static_cast<std::size_t>(kind)]; }
private:
    struct Sent {
        EditKind kind;
        contracts::ConfigurationEdit edit;
        std::future<configuration::EditResult> result;
    };
    void ProjectControls();
    void ProjectApplications();
    configuration::ConfigurationStore& store_;
    configuration::StoreSnapshot current_;
    contracts::Configuration controls_;
    contracts::ApplicationsSnapshot applications_;
    std::deque<Sent> sent_;
    std::optional<contracts::AppearanceEdit> unsent_;
    Clock::time_point due_{};
    std::array<EditOutcome,4> outcomes_{};
};
class StartupPreferences final {
public:
    explicit StartupPreferences(Session& session,std::shared_ptr<startup::Backend> backend={});
    startup::Submission Read() { return controller_->ReadState(); }
    startup::Submission Request(startup::DesiredPreference desired,startup::UserIntent intent);
    std::optional<startup::Completion> Poll();
    startup::Snapshot Snapshot() const noexcept { return controller_->GetSnapshot(); }
    void Stop() noexcept { controller_->Shutdown(); }
private:
    Session& session_;
    std::unique_ptr<startup::Controller> controller_;
    startup::DesiredPreference desired_{startup::DesiredPreference::Off};
};
inline bool StartupApplied(startup::Completion const& completion) noexcept {
    return completion.command!=startup::Command::Read &&
        (completion.result.outcome==startup::Outcome::Applied ||
            completion.result.outcome==startup::Outcome::AlreadyEffective);
}
}
