#include "ConfigurationStore.h"
#include "Storage.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace window_sweaters::configuration {
using namespace contracts;
namespace {
CatalogueSnapshot EmptyCatalogue(std::uint64_t high_water) {
    imports::StoredCatalogue empty; empty.revision_high_water=high_water;
    auto restored=imports::RestoreCatalogue(empty);
    return std::make_shared<const imports::ImportCatalogue>(std::get<imports::ImportCatalogue>(std::move(restored)));
}
}
struct ConfigurationStore::Impl {
    struct Job {
        ConfigurationEdit edit;
        std::promise<EditResult> result;
    };
    explicit Impl(std::filesystem::path directory) : storage(std::move(directory)) {
        auto loaded=storage.Load();
        committed=std::move(loaded.configuration); catalogue=std::move(loaded.catalogue);
        health={loaded.state==StorageState::ready?Status::saved:
            loaded.state==StorageState::io_error?Status::storage_error:Status::recovery_required,loaded.error};
        worker=std::thread([this]{Work();});
    }
    Storage storage;
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::deque<Job> pending;
    Configuration committed;
    CatalogueSnapshot catalogue;
    StorageHealth health;
    RunningWindows windows=std::make_shared<const std::vector<applications::RunningApplicationWindow>>();
    std::map<applications::AppIdentity,std::uint64_t> eligibility_revisions;
    std::uint64_t version=0;
    bool stopping=false;
    std::thread worker;

    EditResult Apply(ConfigurationEdit const& edit) {
        std::unique_lock lock(mutex);
        // Only this worker commits, so these copies stay current while the lock is released.
        const auto current=committed;
        auto next_catalogue=catalogue;
        const bool reset=std::holds_alternative<ResetEdit>(edit);
        if (health.status!=Status::saved && !reset) return {health.status,current,health.error};
        auto next=ConfigurationForCommit(current,edit);
        if (!next) return {Status::invalid,current};
        if (reset) next_catalogue=EmptyCatalogue(next->imports.high_water);
        const auto observed=windows;
        lock.unlock();
        if (auto import=std::get_if<ImportMutation>(&edit)) {
            std::vector<applications::AppMetadata> metadata;
            for (auto const& window:*observed)
                if (auto known=std::get_if<applications::AppMetadata>(window.metadata.get())) metadata.push_back(*known);
            auto prepared=PrepareImport(current.imports,next_catalogue,*import,metadata);
            if (auto failure=std::get_if<imports::Error>(&prepared))
                return {Status::invalid,current,failure->native_error,
                    {static_cast<std::uint32_t>(failure->code)+1,static_cast<std::uint32_t>(failure->line),std::string(failure->reason)}};
            auto candidate=std::get<ImportCandidate>(std::move(prepared));
            next->imports=std::move(candidate.preferences); next_catalogue=std::move(candidate.catalogue);
        }
        if (auto error=storage.Save(*next,next_catalogue,reset)) return {Status::storage_error,current,error};
        lock.lock();
        for (auto& [identity,revision]:eligibility_revisions)
            if (committed.eligibility.Allows(identity)!=next->eligibility.Allows(identity)) revision=next->revision;
        committed=std::move(*next); catalogue=std::move(next_catalogue); health={};
        ++version;
        return {Status::saved,committed};
    }
    void Work() noexcept {
        for (;;) {
            Job job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock,[&]{return stopping||!pending.empty();});
                if (pending.empty()) return;
                job=std::move(pending.front()); pending.pop_front();
            }
            try { job.result.set_value(Apply(job.edit)); }
            catch (...) {
                std::lock_guard lock(mutex);
                job.result.set_value({Status::storage_error,committed,ERROR_NOT_ENOUGH_MEMORY});
            }
        }
    }
};
ConfigurationStore::ConfigurationStore(std::filesystem::path directory) : impl_(std::make_unique<Impl>(std::move(directory))) {}
ConfigurationStore::~ConfigurationStore() { Stop(); }
void ConfigurationStore::Stop() noexcept {
    { std::lock_guard lock(impl_->mutex); impl_->stopping=true; impl_->wake.notify_all(); }
    if (impl_->worker.joinable()) impl_->worker.join();
}
std::future<EditResult> ConfigurationStore::Submit(ConfigurationEdit edit) {
    std::promise<EditResult> result; auto future=result.get_future();
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopping) result.set_value({Status::stopped,impl_->committed});
    else { impl_->pending.push_back({std::move(edit),std::move(result)}); impl_->wake.notify_one(); }
    return future;
}
StoreSnapshot ConfigurationStore::Snapshot() const {
    std::lock_guard lock(impl_->mutex);
    return {impl_->version,impl_->health,{impl_->committed,impl_->catalogue},impl_->windows};
}
CommittedState ConfigurationStore::Committed() const {
    std::lock_guard lock(impl_->mutex); return {impl_->committed,impl_->catalogue};
}
std::uint64_t ConfigurationStore::Revision() const {
    std::lock_guard lock(impl_->mutex); return impl_->committed.revision;
}
std::uint64_t ConfigurationStore::Version() const {
    std::lock_guard lock(impl_->mutex); return impl_->version;
}
std::uint64_t ConfigurationStore::EligibilityRevision(applications::AppIdentity const& identity) const {
    std::lock_guard lock(impl_->mutex);
    auto found=impl_->eligibility_revisions.find(identity);
    return found==impl_->eligibility_revisions.end()?impl_->committed.revision:found->second;
}
void ConfigurationStore::PublishApplications(std::vector<applications::RunningApplicationWindow> windows) {
    auto published=std::make_shared<const std::vector<applications::RunningApplicationWindow>>(std::move(windows));
    std::lock_guard lock(impl_->mutex);
    std::map<applications::AppIdentity,std::uint64_t> revisions;
    for (auto const& window:*published) {
        auto known=std::get_if<applications::AppMetadata>(window.metadata.get());
        if (!known) continue;
        auto previous=impl_->eligibility_revisions.find(known->Identity());
        revisions.try_emplace(known->Identity(),previous==impl_->eligibility_revisions.end()?
            impl_->committed.revision:previous->second);
    }
    impl_->eligibility_revisions=std::move(revisions);
    impl_->windows=std::move(published); ++impl_->version;
}
}
