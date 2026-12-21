// Link with local_storage.cpp and common_helpers.cpp, without the Steam client.
#include "dll/local_storage.h"
#include "common_helpers/atomic_file.hpp"
#include <cassert>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;
std::string get_exe_dirname() { return {}; }
std::string get_full_program_path() { return {}; }
bool file_exists_(const std::string &path) { return fs::is_regular_file(fs::u8path(path)); }
unsigned int file_size_(const std::string &path) { return static_cast<unsigned>(fs::file_size(fs::u8path(path))); }

int main()
{
    const auto root = fs::current_path() / ("storage-tests-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    Local_Storage storage(root.u8string());
    storage.setAppId(123);
    const auto game = root / "123";
    const auto remote = game / "remote";
    const auto file = remote / "profile" / "slot";
    char initial[] = {'s', '\0', 'v'};
    char updated[] = {'n', 'e', 'w'};
    assert(storage.store_data("remote", "profile/slot", initial, sizeof(initial)) == 3);
    assert(atomic_file::read(file) == std::string(initial, 3));
    assert(storage.store_data("remote", "empty", nullptr, 0) == 0);
    assert(fs::file_size(remote / "empty") == 0);
    assert(storage.store_data("remote", "profile/slot", nullptr, 10) < 0);
    assert(atomic_file::read(file) == std::string(initial, 3));
    assert(storage.count_files("remote") == 2);
    assert(atomic_file::write(remote / ".gse-tmp-1-2-3", "interrupted"));
    assert(storage.count_files("remote") == 2);
    assert(atomic_file::write(remote / ".gse-tmp-1-2-X", "real"));
    assert(storage.count_files("remote") == 3);

#ifdef _WIN32
    HANDLE locked = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(locked != INVALID_HANDLE_VALUE);
    assert(storage.store_data("remote", "profile/slot", updated, sizeof(updated)) < 0);
    CloseHandle(locked);
    assert(atomic_file::read(file) == std::string(initial, 3));
#endif
    assert(storage.store_data("remote", "profile/slot", updated, sizeof(updated)) == 3);
    assert(atomic_file::read(file) == "new");
    assert(std::distance(fs::directory_iterator(file.parent_path()), fs::directory_iterator{}) == 1);

    const nlohmann::json original{{"challenge", {{"earned", true}, {"earned_time", 123}}}};
    assert(storage.write_json_file("", "achievements.json", original));
    // Serialization fails for invalid UTF-8. The last valid JSON must survive.
    assert(!storage.write_json_file("", "achievements.json", nlohmann::json{{"bad", "\xff"}}));
    nlohmann::json loaded;
    assert(storage.load_json_file("", "achievements.json", loaded));
    assert(loaded == original);
    assert(storage.write_json_file("", "achievements.json", nlohmann::json::object()));
    assert(storage.load_json_file("", "achievements.json", loaded) && loaded.empty());
    fs::remove_all(root);
}
