/* Copyright (C) 2019 Mr Goldberg
   This file is part of the Goldberg Emulator

   The Goldberg Emulator is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 3 of the License, or (at your option) any later version.

   The Goldberg Emulator is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the Goldberg Emulator; if not, see
   <http://www.gnu.org/licenses/>.  */

#include "dll/steam_screenshots.h"
#include "common_helpers/atomic_file.hpp"

namespace fs = std::filesystem;

Steam_Screenshots::Steam_Screenshots(Local_Storage *storage, SteamCallBacks *cb, RunEveryRunCB *dispatcher)
    : callbacks(cb), pump(dispatcher)
{
    const auto root = storage->get_path("");
    if (!root.empty()) folder = fs::u8path(root) / Local_Storage::screenshots_folder;
    pump->add(&Steam_Screenshots::run, this);
}

Steam_Screenshots::~Steam_Screenshots()
{
    pump->remove(&Steam_Screenshots::run, this);
    writer.stop(true);
    complete(false);
}

void Steam_Screenshots::run(void *self)
{
    static_cast<Steam_Screenshots *>(self)->complete(true);
}

void Steam_Screenshots::attach(bool active)
{
    attached = active;
    if (!active) {
        failures += captures.exchange(0);
        std::lock_guard lock(pending_mutex);
        notifications.clear();
    }
}

void Steam_Screenshots::TriggerScreenshot()
{
    if (hooked) {
        ++requested;
        return;
    }
    auto count = captures.load();
    while (attached && count < 8) {
        if (captures.compare_exchange_weak(count, count + 1)) return;
    }
    capture_failed();
}

bool Steam_Screenshots::take_request()
{
    auto count = captures.load();
    while (count && !captures.compare_exchange_weak(count, count - 1)) {}
    return count != 0;
}

void Steam_Screenshots::HookScreenshots(bool value)
{
    hooked = value;
}

bool Steam_Screenshots::IsScreenshotsHooked()
{
    return hooked;
}

ScreenshotHandle Steam_Screenshots::submit(std::string name, size_t bytes,
    std::function<screenshots::ImagePtr()> image, int vr_type, std::function<screenshots::ImagePtr()> stereo)
{
    std::lock_guard lock(pending_mutex);
    if (folder.empty() || pending.size() >= 48 || !image) return INVALID_SCREENSHOT_HANDLE;
    auto task = writer.submit([dir = folder, name = std::move(name), image = std::move(image),
                               vr_type, stereo = std::move(stereo)] {
        const auto preview = image();
        const auto vr = stereo ? stereo() : nullptr;
        return preview ? screenshots::save(dir, name, *preview, vr_type, vr.get()) : screenshots::Saved{};
    }, bytes);
    if (!task.valid()) return INVALID_SCREENSHOT_HANDLE;
    auto handle = ++next_handle;
    if (!handle) handle = ++next_handle;
    pending.push_back({handle, std::move(task)});
    return handle;
}

std::vector<screenshots::Saved> Steam_Screenshots::take_notifications()
{
    std::lock_guard lock(pending_mutex);
    std::vector<screenshots::Saved> out;
    out.swap(notifications);
    return out;
}

void Steam_Screenshots::complete(bool notify)
{
    // Serial worker, so completed saves are always at the front of the queue.
    std::deque<Pending> finished;
    {
        std::lock_guard lock(pending_mutex);
        while (!pending.empty() && screenshots::ready(pending.front().result)) {
            finished.push_back(std::move(pending.front()));
            pending.pop_front();
        }
    }
    auto send = [&](ScreenshotHandle id, const screenshots::Saved &saved) {
        if (!notify) return;
        ScreenshotReady_t result{};
        result.m_hLocal = id;
        result.m_eResult = saved ? k_EResultOK : k_EResultIOFailure;
        callbacks->addCBResult(result.k_iCallback, &result, sizeof(result));
        if (attached) {
            std::lock_guard lock(pending_mutex);
            if (notifications.size() < 64) notifications.push_back(saved);
        }
    };
    for (auto count = requested.exchange(0); notify && count; --count) {
        ScreenshotRequested_t req{};
        callbacks->addCBResult(req.k_iCallback, &req, sizeof(req));
    }
    for (auto count = failures.exchange(0); notify && count; --count) send(INVALID_SCREENSHOT_HANDLE, {});
    for (auto &item : finished) {
        screenshots::Saved saved;
        try { saved = item.result.get(); }
        catch (const std::exception &e) { PRINT_DEBUG("Screenshot failed: %s", e.what()); }
        if (saved) {
            auto &info = _screenshots[item.handle];
            info.file = saved.file;
            if (saved.vr_type) {
                info.metadatas["vr_type"] = saved.vr_type;
                info.metadatas["vr_file"] = "vr/" + saved.file.name;
            }
            if (!info.metadatas.empty() && !write_metadata(info))
                PRINT_DEBUG("Failed to store screenshot metadata");
        } else {
            _screenshots.erase(item.handle);
        }
        send(item.handle, saved);
    }
}

ScreenshotHandle Steam_Screenshots::WriteScreenshot(void *rgb, uint32 bytes, int width, int height)
{
    if (!rgb || !screenshots::valid_size(width, height) || size_t(width) * height * 3 != bytes)
        return INVALID_SCREENSHOT_HANDLE;
    const auto *pixels = static_cast<const uint8_t *>(rgb);
    std::vector<uint8_t> copy(pixels, pixels + bytes);
    std::lock_guard lock(global_mutex);
    const auto handle = submit(screenshots::timestamp({}), bytes, [input = std::move(copy), width, height] {
        auto image = std::make_shared<screenshots::Image>();
        image->width = width;
        image->height = height;
        image->pixels.resize(size_t(width) * height * 4, 255);
        for (size_t i = 0, j = 0; i < input.size(); i += 3, j += 4)
            std::memcpy(image->pixels.data() + j, input.data() + i, 3);
        return image;
    });
    if (handle) _screenshots.try_emplace(handle);
    return handle;
}

ScreenshotHandle Steam_Screenshots::import_image(const char *file, int w, int h, int vr_type, const char *vr_file)
{
    if (!file || !*file) return INVALID_SCREENSHOT_HANDLE;
    // Own the compressed data before returning. Games may remove temporary
    // files immediately after a successful import.
    auto preview = screenshots::read_image(fs::u8path(file), w, h);
    if (!preview) return INVALID_SCREENSHOT_HANDLE;
    size_t bytes = preview->size();
    std::function<screenshots::ImagePtr()> stereo;
    if (vr_type) {
        if (!vr_file || !*vr_file) return INVALID_SCREENSHOT_HANDLE;
        auto pair = screenshots::read_image(fs::u8path(vr_file));
        if (!pair) return INVALID_SCREENSHOT_HANDLE;
        bytes += pair->size();
        stereo = [data = std::move(*pair)] { return screenshots::decode(data); };
    }
    std::lock_guard lock(global_mutex);
    const auto handle = submit(screenshots::timestamp({}), bytes,
        [data = std::move(*preview)] { return screenshots::decode(data); }, vr_type, std::move(stereo));
    if (handle) _screenshots.try_emplace(handle);
    return handle;
}

ScreenshotHandle Steam_Screenshots::AddScreenshotToLibrary(const char *file, const char *, int w, int h)
{
    if (!screenshots::valid_size(w, h)) return INVALID_SCREENSHOT_HANDLE;
    return import_image(file, w, h, 0, nullptr);
}

ScreenshotHandle Steam_Screenshots::AddVRScreenshotToLibrary(EVRScreenshotType type, const char *file, const char *vr_file)
{
    if (type < k_EVRScreenshotType_Mono || type > k_EVRScreenshotType_StereoPanorama)
        return INVALID_SCREENSHOT_HANDLE;
    return import_image(file, 0, 0, static_cast<int>(type), vr_file);
}

bool Steam_Screenshots::write_metadata(const screenshot_infos_t &info)
{
    if (info.file.name.empty()) return true; // deferred until the save completes
    if (!screenshots::current(folder, info.file)) return false;
    auto path = folder / fs::u8path(info.file.name);
    return atomic_file::write(path.replace_extension(".json"),
        info.metadatas.dump(2, ' ', false, nlohmann::json::error_handler_t::replace));
}

bool Steam_Screenshots::SetLocation(ScreenshotHandle id, const char *location)
{
    std::lock_guard lock(global_mutex);
    const auto entry = _screenshots.find(id);
    if (entry == _screenshots.end() || !location) return false;
    entry->second.metadatas["locations"].push_back(location);
    return write_metadata(entry->second);
}

bool Steam_Screenshots::TagUser(ScreenshotHandle id, CSteamID steam_id)
{
    std::lock_guard lock(global_mutex);
    const auto entry = _screenshots.find(id);
    if (entry == _screenshots.end()) return false;
    entry->second.metadatas["users"].push_back(uint64_t(steam_id.ConvertToUint64()));
    return write_metadata(entry->second);
}

bool Steam_Screenshots::TagPublishedFile(ScreenshotHandle id, PublishedFileId_t file)
{
    std::lock_guard lock(global_mutex);
    const auto entry = _screenshots.find(id);
    if (entry == _screenshots.end()) return false;
    entry->second.metadatas["published_files"].push_back(uint64_t(file));
    return write_metadata(entry->second);
}
