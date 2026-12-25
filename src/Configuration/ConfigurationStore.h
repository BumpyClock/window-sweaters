#pragma once
#include "..\Contracts\ConfigurationEdit.h"
#include "ImportState.h"
#include <windows.h>
#include <filesystem>
#include <future>
#include <memory>

namespace window_sweaters::configuration {
enum class Status { saved, invalid, storage_error, recovery_required, stopped };
struct EditResult {
    Status status = Status::saved;
    contracts::Configuration configuration{};
    DWORD error = ERROR_SUCCESS;
    contracts::ImportFailure import_failure;
};
struct CommittedState {
    contracts::Configuration configuration;
    CatalogueSnapshot catalogue;
};
struct StorageHealth {
    Status status = Status::saved;
    DWORD error = ERROR_SUCCESS;
    bool operator==(StorageHealth const&) const = default;
};
using RunningWindows = std::shared_ptr<const std::vector<applications::RunningApplicationWindow>>;
struct StoreSnapshot {
    std::uint64_t version = 0;
    StorageHealth health;
    CommittedState committed;
    RunningWindows windows;
};
// The caller must hold StorageOwnership of the directory for the store's entire lifetime.
class ConfigurationStore {
public:
    explicit ConfigurationStore(std::filesystem::path directory);
    ~ConfigurationStore();
    ConfigurationStore(ConfigurationStore const&) = delete;
    ConfigurationStore& operator=(ConfigurationStore const&) = delete;
    void Stop() noexcept;
    std::future<EditResult> Submit(contracts::ConfigurationEdit edit);
    StoreSnapshot Snapshot() const;
    CommittedState Committed() const;
    std::uint64_t Revision() const;
    std::uint64_t Version() const;
    void PublishApplications(std::vector<applications::RunningApplicationWindow> windows);
    std::uint64_t EligibilityRevision(applications::AppIdentity const& identity) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
