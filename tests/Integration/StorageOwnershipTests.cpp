#include "..\..\src\Configuration\StorageOwnership.h"
#include "..\..\src\Configuration\Storage.h"
#include <winioctl.h>
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace window_sweaters::configuration;
namespace {
int checks = 0;
void Require(bool value, char const* label) {
    ++checks;
    if (!value) throw std::runtime_error(label);
}
std::filesystem::path Self() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}
std::filesystem::path ScratchRoot() {
    return Self().parent_path().parent_path().parent_path() / L"test";
}
OwnershipState StateOf(std::filesystem::path const& directory) {
    return StorageOwnership::Acquire(directory).State();
}
void RunChild(wchar_t const* mode, std::filesystem::path const& directory, DWORD expected) {
    const auto image = Self();
    std::wstring command = L"\"" + image.native() + L"\" " + mode + L" \"" + directory.native() + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    Require(CreateProcessW(image.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, image.parent_path().c_str(), &startup, &process) != FALSE,
        "Launch the test helper");
    Handle thread(process.hThread), child(process.hProcess);
    auto wait = WaitForSingleObject(child.get(), 15000);
    if (wait != WAIT_OBJECT_0) {
        TerminateProcess(child.get(), 99);
        WaitForSingleObject(child.get(), 5000);
    }
    Require(wait == WAIT_OBJECT_0, "The helper exits in time");
    DWORD result = 99;
    Require(GetExitCodeProcess(child.get(), &result) && result == expected, "The helper reports the expected ownership outcome");
}
void Junction(std::filesystem::path const& alias, std::filesystem::path const& target) {
    std::filesystem::create_directory(alias);
    Handle directory(CreateFileW(alias.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    Require(bool(directory), "Open an isolated directory for a canonical alias");
    struct Header {
        DWORD tag;
        WORD length, reserved, substitute_offset, substitute_length, print_offset, print_length;
    };
    static_assert(sizeof(Header) == 16);
    auto substitute = L"\\??\\" + target.native();
    auto print = target.native();
    auto substitute_bytes = (substitute.size() + 1) * sizeof(wchar_t);
    auto print_bytes = (print.size() + 1) * sizeof(wchar_t);
    std::vector<std::byte> bytes(sizeof(Header) + substitute_bytes + print_bytes);
    Header header{IO_REPARSE_TAG_MOUNT_POINT, static_cast<WORD>(bytes.size() - 8), 0, 0,
        static_cast<WORD>(substitute.size() * sizeof(wchar_t)), static_cast<WORD>(substitute_bytes),
        static_cast<WORD>(print.size() * sizeof(wchar_t))};
    std::memcpy(bytes.data(), &header, sizeof(header));
    std::memcpy(bytes.data() + sizeof(header), substitute.c_str(), substitute_bytes);
    std::memcpy(bytes.data() + sizeof(header) + substitute_bytes, print.c_str(), print_bytes);
    DWORD returned = 0;
    Require(DeviceIoControl(directory.get(), FSCTL_SET_REPARSE_POINT, bytes.data(),
        static_cast<DWORD>(bytes.size()), nullptr, 0, &returned, nullptr) != FALSE,
        "Create a real junction alias without registry or elevation");
}
void IsolationCases(std::filesystem::path const& root) {
    const auto production = DefaultStorageDirectory();
    for (auto const& path : {std::filesystem::path(L"relative"), std::filesystem::path(L"\\\\server\\share\\storage"),
             production, production / L"test-child", production.parent_path()})
        Require(StateOf(path) == OwnershipState::invalid_directory,
            "Isolated storage must be a local absolute path that does not overlap the user's profile");
    auto alias = root / L"production-alias";
    std::filesystem::create_directories(production.parent_path());
    Junction(alias, production.parent_path());
    Require(StateOf(alias) == OwnershipState::invalid_directory, "A junction to the user's profile is not isolated");
    Require(RemoveDirectoryW(alias.c_str()) != FALSE, "Remove the junction, not its target");
}
void ContentionCases(std::filesystem::path const& root) {
    const auto directory = root / L"writer";
    auto first = std::make_unique<StorageOwnership>(StorageOwnership::Acquire(directory));
    Require(first->State() == OwnershipState::owned && first->Directory() == directory, "The first process owns the directory");
    const auto second = StorageOwnership::Acquire(directory);
    Require(second.State() == OwnershipState::already_running && second.Error() == ERROR_SHARING_VIOLATION &&
            second.Directory() == directory, "A second owner learns which directory is in use");
    RunChild(L"--contend", directory, 0);
    auto casing = directory.native();
    std::transform(casing.begin(), casing.end(), casing.begin(), [](wchar_t c) { return static_cast<wchar_t>(towupper(c)); });
    Require(StateOf(casing) == OwnershipState::already_running, "A different case names the same directory");
    Require(StateOf(directory / L"unused" / L".." / L".") == OwnershipState::already_running, "Dot segments name the same directory");
    auto alias = root / L"junction";
    Junction(alias, directory);
    const auto through_alias = StorageOwnership::Acquire(alias);
    Require(through_alias.State() == OwnershipState::already_running && through_alias.Directory() == directory,
        "A junction resolves to the directory that is in use");
    first.reset();
    {
        const auto again = StorageOwnership::Acquire(alias);
        Require(again.State() == OwnershipState::owned && again.Directory() == directory,
            "Releasing ownership lets the next process take the resolved directory");
    }
    Require(RemoveDirectoryW(alias.c_str()) != FALSE, "Remove the junction, not its target");
    const auto crashed = root / L"crashed-writer";
    RunChild(L"--crash-owner", crashed, 23);
    Require(StateOf(crashed) == OwnershipState::owned, "A lock file left by a crashed process does not block the next one");
}
void BlockedLockFile(std::filesystem::path const& root) {
    const auto directory = root / L"bad-lock", lock = directory / L"configuration.writer.lock";
    std::filesystem::create_directories(lock);
    Require(StateOf(directory) == OwnershipState::access_denied, "A directory in place of the lock file is not ownership");
    std::filesystem::remove(lock);
    Require(StateOf(directory) == OwnershipState::owned, "A failed attempt leaves nothing locked");
}
}
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 3) {
            auto directory = std::filesystem::weakly_canonical(argv[2]);
            auto scratch = std::filesystem::weakly_canonical(ScratchRoot()).native() + L"\\";
            Require(directory.native().starts_with(scratch), "Test helpers only use storage under out\\test");
            const auto ownership = StorageOwnership::Acquire(directory);
            if (std::wstring(argv[1]) == L"--contend") return ownership.State() == OwnershipState::already_running ? 0 : 1;
            if (std::wstring(argv[1]) == L"--crash-owner" && ownership.State() == OwnershipState::owned)
                TerminateProcess(GetCurrentProcess(), 23);
            return 2;
        }
        auto root = ScratchRoot() / (L"storage-ownership-" + std::to_wstring(GetCurrentProcessId()) +
                                    L"-" + std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(root);
        std::error_code ignored;
        try {
            IsolationCases(root);
            ContentionCases(root);
            BlockedLockFile(root);
        } catch (...) {
            std::filesystem::remove_all(root, ignored);
            throw;
        }
        std::filesystem::remove_all(root, ignored);
        std::cout << "StorageOwnership: " << checks << " checks passed\n";
        return 0;
    } catch (std::exception const& error) {
        std::cerr << "StorageOwnership failed: " << error.what() << '\n';
        return 1;
    }
}
