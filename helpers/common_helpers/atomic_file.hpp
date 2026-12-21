#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace atomic_file {
namespace fs = std::filesystem;

inline std::optional<std::string> read(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const auto length = in.tellg();
    if (length < 0) return {};
    std::string bytes(static_cast<size_t>(length), '\0');
    if (!in.seekg(0) || !in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return {};
    return bytes;
}

// A process may have stopped before replacing the target. Never expose a
// staging file as a game save. Match the complete name emitted by write().
inline bool is_temporary(const fs::path &path)
{
    const auto name = path.filename().u8string();
    constexpr std::string_view prefix = ".gse-tmp-";
    if (name.compare(0, prefix.size(), prefix)) return false;
    auto pos = prefix.size();
    for (int field = 0; field < 3; ++field) {
        auto end = name.find_first_not_of("0123456789", pos);
        if (pos >= name.size() || end == pos) return false;
        if (field == 2) return end == std::string::npos;
        if (end == std::string::npos || name[end] != '-') return false;
        pos = end + 1;
    }
    return false;
}

// Write in the destination directory. A failed operation never removes the original.
inline bool write(const fs::path &path, std::string_view bytes, bool replace = true,
                  const std::string *expected = nullptr)
{
    static std::atomic<unsigned long> serial{};
#ifdef _WIN32
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = getpid();
#endif
    fs::path tmp = path.parent_path() / (".gse-tmp-" + std::to_string(pid) + "-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
        std::to_string(serial.fetch_add(1)));
    struct Cleanup {
        const fs::path &path;
        ~Cleanup() { std::error_code ec; fs::remove(path, ec); }
    } cleanup{tmp};
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out || !out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return false;
    out.close();
    if (!out) return false;
    if (expected && read(path) != *expected) return false;
#ifdef _WIN32
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH |
        (replace ? MOVEFILE_REPLACE_EXISTING : 0)) != FALSE;
#else
    std::error_code ec;
    if (replace) {
        const auto status = fs::status(path, ec);
        if (!ec && fs::is_regular_file(status)) {
            fs::permissions(tmp, status.permissions(), ec);
            if (ec) return false;
        }
        fs::rename(tmp, path, ec);
    } else {
        fs::create_hard_link(tmp, path, ec);
    }
    return !ec;
#endif
}
} // namespace atomic_file
