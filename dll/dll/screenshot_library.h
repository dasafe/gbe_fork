#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace screenshots {
namespace fs = std::filesystem;
constexpr size_t max_pixels = 8192u * 4096;
constexpr size_t max_file_size = 192u * 1024 * 1024;

inline bool valid_size(int w, int h)
{
    return w > 0 && h > 0 && w <= 32768 && h <= 32768 && size_t(w) * h <= max_pixels;
}

struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> pixels;
    bool valid() const { return valid_size(width, height) && pixels.size() == size_t(width) * height * 4; }
};
using ImagePtr = std::shared_ptr<const Image>;

struct File {
    std::string name;
    std::time_t modified = 0;
    fs::file_time_type stamp{};
    uintmax_t bytes = 0;
    bool operator==(const File &other) const {
        return name == other.name && bytes == other.bytes && stamp == other.stamp;
    }
};

struct Crop { int left = 0, top = 0, right = 0, bottom = 0; };
struct Saved {
    File file;
    int vr_type = 0;
    explicit operator bool() const { return !file.name.empty(); }
};
struct Removed {
    bool removed = false;
    bool cleaned = false;
};

std::optional<std::string> read_image(const fs::path &path, int width = 0, int height = 0);
ImagePtr decode(const std::string &encoded, bool thumbnail = false);
ImagePtr load(const fs::path &path, bool thumbnail);
ImagePtr crop(const Image &image, Crop area);
std::string timestamp(const std::string &format);
Saved save(const fs::path &folder, const std::string &stem, const Image &image,
           int vr_type = 0, const Image *vr = nullptr);
std::vector<File> scan(const fs::path &folder);
bool current(const fs::path &folder, const File &file);
Removed remove(const fs::path &folder, const File &file);
bool copy_to_clipboard(const Image &image);
} // namespace screenshots
