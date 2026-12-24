#pragma once
#include "Handle.h"
#include <filesystem>
#include <string>

namespace window_sweaters::configuration {
bool OwnedByCurrentUser(HANDLE handle);
enum class OwnershipState { owned, already_running, invalid_directory, access_denied, failed };
class StorageOwnership {
public:
    // An empty directory selects the user's profile. Any other directory must be isolated from it.
    static StorageOwnership Acquire(std::filesystem::path const& isolated_directory = {}) noexcept;
    OwnershipState State() const noexcept { return state_; }
    DWORD Error() const noexcept { return error_; }
    // Resolved directory; also set when another process already owns it.
    std::filesystem::path const& Directory() const noexcept { return directory_; }
private:
    OwnershipState state_ = OwnershipState::failed;
    DWORD error_ = ERROR_SUCCESS;
    std::filesystem::path directory_;
    Handle directory_handle_, writer_lock_;
};
}
