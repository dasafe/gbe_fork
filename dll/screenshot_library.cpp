#include "dll/screenshot_library.h"
#include "common_helpers/atomic_file.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>
#ifdef __linux__
#include <spawn.h>
#include <sys/wait.h>
#include <cerrno>
#endif

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_TGA
#include "stb/stb_image.h"
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
// The bundled sRGB SIMD routine forms a pointer before its lookup table.
// Use the scalar sRGB path in this translation unit only (background thumbnails).
#define STBIR_NO_SIMD
#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb/stb_image_resize2.h"

namespace screenshots {

static bool dimensions(const std::string &encoded, int &width, int &height)
{
    return !encoded.empty() && encoded.size() <= max_file_size &&
        stbi_info_from_memory(reinterpret_cast<const stbi_uc *>(encoded.data()),
            int(encoded.size()), &width, &height, nullptr) && valid_size(width, height);
}

std::optional<std::string> read_image(const fs::path &path, int width, int height)
{
    std::error_code ec;
    if (fs::file_size(path, ec) > max_file_size || ec) return {};
    auto encoded = atomic_file::read(path);
    int w{}, h{};
    if (!encoded || !dimensions(*encoded, w, h) ||
        (width && w != width) || (height && h != height)) return {};
    return encoded;
}

ImagePtr decode(const std::string &encoded, bool thumbnail)
{
    int w{}, h{};
    if (!dimensions(encoded, w, h)) return {};
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> src(
        stbi_load_from_memory(reinterpret_cast<const stbi_uc *>(encoded.data()), int(encoded.size()),
                              &w, &h, nullptr, 4), stbi_image_free);
    if (!src || !valid_size(w, h)) return {};
    auto image = std::make_shared<Image>();
    const double scale = thumbnail ? std::min({1.0, 160.0 / w, 90.0 / h}) : 1.0;
    image->width = std::max(1, int(std::round(scale * w)));
    image->height = std::max(1, int(std::round(scale * h)));
    image->pixels.resize(size_t(image->width) * image->height * 4);
    if (scale == 1.0) {
        std::memcpy(image->pixels.data(), src.get(), image->pixels.size());
    } else if (!stbir_resize_uint8_srgb(src.get(), w, h, 0, image->pixels.data(),
                image->width, image->height, 0, STBIR_RGBA)) {
        return {};
    }
    return image;
}

ImagePtr load(const fs::path &path, bool thumbnail)
{
    const auto data = read_image(path);
    return data ? decode(*data, thumbnail) : nullptr;
}

ImagePtr crop(const Image &image, Crop area)
{
    if (!image.valid()) return {};
    const int left = std::clamp(area.left, 0, image.width);
    const int top = std::clamp(area.top, 0, image.height);
    const int width = std::clamp(area.right, 0, image.width) - left;
    const int height = std::clamp(area.bottom, 0, image.height) - top;
    if (!valid_size(width, height)) return {};
    auto out = std::make_shared<Image>();
    out->width = width;
    out->height = height;
    out->pixels.resize(size_t(width) * height * 4);
    for (int y = 0; y < height; ++y) {
        std::memcpy(out->pixels.data() + size_t(y) * width * 4,
                    image.pixels.data() + (size_t(top + y) * image.width + left) * 4, size_t(width) * 4);
    }
    return out;
}

std::string timestamp(const std::string &format)
{
    const auto now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buf[128]{};
    if (format.empty() || !std::strftime(buf, sizeof buf, format.c_str(), &local))
        std::strftime(buf, sizeof buf, "%Y-%m-%d_%H-%M-%S", &local);
    std::string name(buf);
    for (auto &c : name)
        if (static_cast<unsigned char>(c) < 32 || std::strchr(":/\\*?\"<>|", c)) c = '.';
    return name;
}

static File describe(const fs::path &path)
{
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(path, ec))) return {};
    const auto bytes = fs::file_size(path, ec);
    if (ec) return {};
    const auto time = fs::last_write_time(path, ec);
    if (ec) return {};
    const auto modified = std::chrono::system_clock::now() +
        std::chrono::duration_cast<std::chrono::system_clock::duration>(time - fs::file_time_type::clock::now());
    return {path.filename().u8string(), std::chrono::system_clock::to_time_t(modified), time, bytes};
}

static std::string encode(const Image &image)
{
    if (!image.valid()) return {};
    int length = 0;
    auto *bytes = stbi_write_png_to_mem(image.pixels.data(), image.width * 4, image.width, image.height, 4, &length);
    if (!bytes) return {};
    std::unique_ptr<unsigned char, decltype(&std::free)> guard(bytes, std::free);
    return {reinterpret_cast<const char *>(bytes), static_cast<size_t>(length)};
}

Saved save(const fs::path &folder, const std::string &stem, const Image &image, int vr_type, const Image *vr)
{
    if (folder.empty() || stem.empty() || fs::u8path(stem).has_parent_path() || !image.valid() ||
        (!!vr_type != !!vr)) return {};
    const auto png = encode(image);
    const auto paired = vr ? encode(*vr) : std::string{};
    if (png.empty() || (vr && paired.empty())) return {};
    std::error_code ec;
    fs::create_directories(vr ? folder / "vr" : folder, ec);
    if (ec) return {};
    for (unsigned index = 0; index < 10000; ++index) {
        const auto id = index ? stem + "_" + std::to_string(index) : stem;
        const auto filename = fs::u8path(id + ".png");
        const auto path = folder / filename;
        const auto vr_path = folder / "vr" / filename;
        if (fs::exists(path, ec) || fs::exists(folder / fs::u8path(id + ".json"), ec) ||
            fs::exists(vr_path, ec)) continue;
        if (!atomic_file::write(path, png, false)) {
            if (fs::exists(path, ec)) continue; // a second instance won the filename
            return {};
        }
        if (vr && !atomic_file::write(vr_path, paired, false)) {
            fs::remove(path, ec);
            return {};
        }
        return {describe(path), vr_type};
    }
    return {};
}

std::vector<File> scan(const fs::path &folder)
{
    std::vector<File> files;
    if (folder.empty() || !fs::exists(folder)) return files;
    for (const auto &entry : fs::directory_iterator(folder)) {
        auto ext = entry.path().extension().u8string();
        if (ext != ".png" && ext != ".PNG") continue;
        auto file = describe(entry.path());
        if (!file.name.empty()) files.push_back(std::move(file));
    }
    return files;
}

bool current(const fs::path &folder, const File &file)
{
    const auto name = fs::u8path(file.name);
    if (folder.empty() || name.has_parent_path() || name.empty()) return false;
    return describe(folder / name) == file;
}

Removed remove(const fs::path &folder, const File &file)
{
    // A rescan or external replacement must not retarget a confirmation.
    if (!current(folder, file)) return {};
    const auto filename = fs::u8path(file.name);
    auto path = folder / filename;
    std::error_code ec;
    if (!fs::remove(path, ec)) return {};
    fs::remove(path.replace_extension(".json"), ec);
    const bool metadata_ok = !ec;
    fs::remove(folder / "vr" / filename, ec);
    return {true, metadata_ok && !ec};
}

bool copy_to_clipboard(const Image &image)
{
    if (!image.valid()) return false;
#ifdef _WIN32
    HWND owner = GetForegroundWindow();
    DWORD pid{};
    if (!owner || !GetWindowThreadProcessId(owner, &pid) || pid != GetCurrentProcessId()) return false;
    auto memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + image.pixels.size());
    if (!memory) return false;
    auto *header = static_cast<BITMAPINFOHEADER *>(GlobalLock(memory));
    if (!header) {
        GlobalFree(memory);
        return false;
    }
    *header = {};
    header->biSize = sizeof(*header);
    header->biWidth = image.width;
    header->biHeight = -image.height; // top-down DIB
    header->biPlanes = 1;
    header->biBitCount = 32;
    header->biCompression = BI_RGB;
    header->biSizeImage = static_cast<DWORD>(image.pixels.size());
    auto *dst = reinterpret_cast<uint8_t *>(header + 1);
    for (size_t i = 0; i < image.pixels.size(); i += 4) {
        dst[i] = image.pixels[i + 2];
        dst[i + 1] = image.pixels[i + 1];
        dst[i + 2] = image.pixels[i];
        dst[i + 3] = 255;
    }
    GlobalUnlock(memory);
    bool copied = false;
    if (OpenClipboard(owner)) {
        copied = EmptyClipboard() && SetClipboardData(CF_DIB, memory);
        CloseClipboard();
    }
    if (!copied) GlobalFree(memory); // ownership transfers on success
    return copied;
#elif defined(__linux__)
    // Native clipboard helpers accept a PNG stream. No filename or shell command.
    const auto png = encode(image);
    std::unique_ptr<FILE, decltype(&std::fclose)> input(std::tmpfile(), std::fclose);
    if (!input || png.empty() || std::fwrite(png.data(), 1, png.size(), input.get()) != png.size()) return false;
    std::rewind(input.get());
    const char *wayland[] = {"wl-copy", "--type", "image/png", nullptr};
    const char *x11[] = {"xclip", "-selection", "clipboard", "-t", "image/png", "-i", nullptr};
    auto argv = std::getenv("WAYLAND_DISPLAY") ? wayland : x11;
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions)) return false;
    pid_t pid{};
    const bool started = !posix_spawn_file_actions_adddup2(&actions, fileno(input.get()), STDIN_FILENO) &&
        !posix_spawnp(&pid, argv[0], &actions, nullptr, const_cast<char **>(argv), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (!started) return false;
    int status{};
    while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return false;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#else
    return false;
#endif
}

} // namespace screenshots
