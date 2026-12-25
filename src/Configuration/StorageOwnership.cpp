#include "StorageOwnership.h"
#include "Storage.h"
#include <aclapi.h>
#include <sddl.h>
#include <stdexcept>
#include <vector>

namespace window_sweaters::configuration {
namespace {
constexpr wchar_t lock_filename[] = L"configuration.writer.lock";

std::vector<std::byte> TokenInformation(TOKEN_INFORMATION_CLASS type) {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) throw std::runtime_error("Cannot open process token");
    Handle token(raw);
    DWORD size = 0;
    GetTokenInformation(token.get(), type, nullptr, 0, &size);
    std::vector<std::byte> bytes(size);
    if (!size || !GetTokenInformation(token.get(), type, bytes.data(), size, &size))
        throw std::runtime_error("Cannot read process token");
    return bytes;
}
bool MediumIntegrity() {
    auto integrity = TokenInformation(TokenIntegrityLevel);
    auto sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(integrity.data())->Label.Sid;
    auto level = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
    return level >= SECURITY_MANDATORY_MEDIUM_RID && level < SECURITY_MANDATORY_HIGH_RID;
}
bool OverlappingPaths(std::filesystem::path const& a, std::filesystem::path const& b) {
    auto first = a.native(), second = b.native();
    while (first.size() > 3 && first.back() == L'\\') first.pop_back();
    while (second.size() > 3 && second.back() == L'\\') second.pop_back();
    if (first.size() > second.size()) first.swap(second);
    if (CompareStringOrdinal(first.c_str(), static_cast<int>(first.size()),
        second.c_str(), static_cast<int>(first.size()), TRUE) != CSTR_EQUAL) return false;
    return first.size() == second.size() || first.back() == L'\\' || second[first.size()] == L'\\';
}
bool LocalAbsolutePath(std::filesystem::path const& path) {
    auto text = path.native();
    if (text.size() < 3 || text.size() >= 32767 || !path.is_absolute() ||
        !((text[0] >= L'A' && text[0] <= L'Z') || (text[0] >= L'a' && text[0] <= L'z')) ||
        text[1] != L':' || (text[2] != L'\\' && text[2] != L'/')) return false;
    for (std::size_t i = 2; i < text.size(); ++i)
        if (text[i] < L' ' || text[i] == L'"' || text[i] == L':' ||
            text[i] == L'*' || text[i] == L'?' || text[i] == L'|' ||
            text[i] == L'<' || text[i] == L'>') return false;
    return true;
}
std::filesystem::path FinalPath(HANDLE handle) {
    std::wstring text(32768, L'\0');
    auto size = GetFinalPathNameByHandleW(handle, text.data(), static_cast<DWORD>(text.size()),
                                        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!size || size >= text.size()) throw std::runtime_error("Cannot resolve storage identity");
    text.resize(size);
    if (text.starts_with(L"\\\\?\\")) text.erase(0, 4);
    std::filesystem::path path(text);
    if (!LocalAbsolutePath(path)) throw std::invalid_argument("Local storage required");
    return path.lexically_normal();
}
bool OwnedBy(HANDLE handle, std::wstring const& sid) {
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    auto error = GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
                                 &owner, nullptr, nullptr, nullptr, &descriptor);
    if (error != ERROR_SUCCESS) return false;
    LPWSTR text = nullptr;
    bool same = owner && ConvertSidToStringSidW(owner, &text) &&
                CompareStringOrdinal(text, -1, sid.c_str(), -1, FALSE) == CSTR_EQUAL;
    LocalFree(text);
    LocalFree(descriptor);
    return same;
}
bool OrdinaryFile(HANDLE handle) {
    BY_HANDLE_FILE_INFORMATION info{};
    return GetFileInformationByHandle(handle, &info) &&
           !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}
std::wstring CurrentUserSid() {
    auto user = TokenInformation(TokenUser);
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &text))
        throw std::runtime_error("Cannot read user identity");
    std::wstring sid(text);
    LocalFree(text);
    return sid;
}
}

bool OwnedByCurrentUser(HANDLE handle) { return OwnedBy(handle, CurrentUserSid()); }
StorageOwnership StorageOwnership::Acquire(std::filesystem::path const& isolated_directory) noexcept {
    StorageOwnership result;
    auto fail = [&](OwnershipState state, DWORD error) {
        result.state_ = state;
        result.error_ = error;
        OutputDebugStringW(L"Window Sweaters: configuration ownership was not acquired.\n");
        return std::move(result);
    };
    try {
        const bool isolated = !isolated_directory.empty();
        if (isolated && !LocalAbsolutePath(isolated_directory))
            return fail(OwnershipState::invalid_directory, ERROR_INVALID_PARAMETER);
        if (!MediumIntegrity()) return fail(OwnershipState::access_denied, ERROR_ACCESS_DENIED);
        auto user_sid = CurrentUserSid();
        auto production = DefaultStorageDirectory();
        auto requested = (isolated ? isolated_directory : production).lexically_normal().make_preferred();
        auto production_canonical = std::filesystem::weakly_canonical(production);
        if (!LocalAbsolutePath(requested) ||
            (isolated && OverlappingPaths(std::filesystem::weakly_canonical(requested), production_canonical)))
            return fail(OwnershipState::invalid_directory, ERROR_INVALID_PARAMETER);
        std::filesystem::create_directories(requested);
        Handle directory(CreateFileW(requested.c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        if (!directory) return fail(OwnershipState::access_denied, GetLastError());
        // Package filesystem redirection can differ from the logical known-folder path.
        result.directory_ = FinalPath(directory.get());
        if (!OwnedBy(directory.get(), user_sid)) return fail(OwnershipState::access_denied, ERROR_ACCESS_DENIED);
        if (isolated && OverlappingPaths(result.directory_, production_canonical))
            return fail(OwnershipState::invalid_directory, ERROR_INVALID_PARAMETER);

        PSECURITY_DESCRIPTOR descriptor = nullptr;
        auto sddl = L"D:P(A;;GA;;;" + user_sid + L")";
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr))
            return fail(OwnershipState::access_denied, GetLastError());
        SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
        Handle writer(CreateFileW((result.directory_ / lock_filename).c_str(), GENERIC_READ | GENERIC_WRITE | READ_CONTROL,
            0, &security, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        auto lock_error = writer ? ERROR_SUCCESS : GetLastError();
        LocalFree(descriptor);
        if (!writer)
            return fail(lock_error == ERROR_SHARING_VIOLATION ? OwnershipState::already_running :
                OwnershipState::access_denied, lock_error);
        if (!OrdinaryFile(writer.get()) || !OwnedBy(writer.get(), user_sid))
            return fail(OwnershipState::access_denied, ERROR_ACCESS_DENIED);
        result.directory_handle_ = std::move(directory);
        result.writer_lock_ = std::move(writer);
        result.state_ = OwnershipState::owned;
        return result;
    } catch (std::filesystem::filesystem_error const& error) {
        return fail(OwnershipState::failed, static_cast<DWORD>(error.code().value()));
    } catch (std::invalid_argument const&) {
        return fail(OwnershipState::invalid_directory, ERROR_INVALID_PARAMETER);
    } catch (...) {
        return fail(OwnershipState::failed, ERROR_GEN_FAILURE);
    }
}
}
