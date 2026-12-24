#pragma once
#include "..\Configuration\ConfigurationStore.h"
#include <filesystem>
#include <memory>
#include <optional>

namespace window_sweaters::settings {
class SettingsThread {
public:
    SettingsThread(configuration::ConfigurationStore& store,std::filesystem::path log_directory);
    ~SettingsThread();
    SettingsThread(SettingsThread const&)=delete;
    SettingsThread& operator=(SettingsThread const&)=delete;
    void Show() noexcept;
    std::optional<HRESULT> TakeFailure();
    void Stop() noexcept;
    struct Impl;
private:
    std::unique_ptr<Impl> impl_;
};
}
