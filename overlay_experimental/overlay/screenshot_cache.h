#pragma once

#include "dll/screenshot_library.h"
#include "dll/screenshot_worker.h"
#include "InGameOverlay/RendererHook.h"
#include <map>

namespace screenshots {

// Render-thread only. Each slot owns both the GPU resource and the CPU pixels
// borrowed by AttachResource, including while a deferred upload is pending.
class Cache {
    using Resource = InGameOverlay::RendererResource_t;
    struct Delete { void operator()(Resource *ptr) const { ptr->Delete(); } };
public:
    struct Slot {
        std::future<ImagePtr> pending;
        ImagePtr pixels;
        std::unique_ptr<Resource, Delete> texture;
        uint64_t used = 0;
        bool failed = false;

        uint64_t id() const { return texture ? texture->GetResourceId() : 0; }
    };

private:
    using Key = std::pair<std::string, bool>;
    std::map<Key, Slot> slots;
    uint64_t frame = 0;
    size_t resident = 0;
    size_t decoding = 0;
    unsigned uploads = 0;
    static constexpr size_t budget = 256u * 1024 * 1024;
    static constexpr size_t max_thumbs = 192;

public:
    void begin_frame()
    {
        ++frame;
        uploads = 0;
        for (auto it = slots.begin(); it != slots.end();) {
            auto &slot = it->second;
            const auto age = frame - slot.used;
            if (age <= (it->first.second ? 30u : 1u) || (slot.pending.valid() && !ready(slot.pending))) {
                ++it;
                continue;
            }
            if (slot.pixels) resident -= slot.pixels->pixels.size();
            if (slot.pending.valid() && !it->first.second) --decoding;
            it = slots.erase(it);
        }
    }

    void invalidate(const std::string &name)
    {
        for (bool is_thumbnail : {false, true}) {
            auto it = slots.find({name, is_thumbnail});
            if (it == slots.end()) continue;
            if (it->second.pixels) resident -= it->second.pixels->pixels.size();
            if (!is_thumbnail && it->second.pending.valid()) --decoding;
            slots.erase(it);
        }
    }

    void clear()
    {
        slots.clear();
        resident = decoding = 0;
    }

    // One instance per filename and resolution, shared by every pin and
    // preview. A zero texture ID is not a request to decode or attach again.
    template<class Factory>
    Slot *get(Worker &worker, const fs::path &dir, const std::string &name, bool is_thumbnail, Factory create)
    {
        auto key = Key{name, is_thumbnail};
        auto it = slots.find(key);
        if (it == slots.end()) {
            if (is_thumbnail && slots.size() >= max_thumbs) {
                auto oldest = slots.end();
                for (auto p = slots.begin(); p != slots.end(); ++p) {
                    if (p->first.second && p->second.used + 1 < frame &&
                        (oldest == slots.end() || p->second.used < oldest->second.used)) oldest = p;
                }
                if (oldest == slots.end()) return nullptr;
                if (oldest->second.pixels) resident -= oldest->second.pixels->pixels.size();
                slots.erase(oldest);
            }
            it = slots.try_emplace(std::move(key)).first;
        }
        auto &slot = it->second;
        slot.used = frame;
        if (slot.failed || slot.texture) return &slot;
        if (!slot.pixels) {
            if (!slot.pending.valid()) {
                if (!is_thumbnail && decoding) return &slot;
                slot.pending = worker.submit([file = dir / fs::u8path(name), is_thumbnail] {
                    return load(file, is_thumbnail);
                }, 0, is_thumbnail ? Worker::Priority::thumbnail : Worker::Priority::preview);
                if (!is_thumbnail && slot.pending.valid()) ++decoding;
                return &slot;
            }
            if (!ready(slot.pending)) return &slot;
            if (!is_thumbnail) --decoding;
            try { slot.pixels = slot.pending.get(); } catch (...) { slot.failed = true; }
            if (!slot.pixels || slot.pixels->pixels.size() > budget - resident) {
                slot.pixels.reset();
                slot.failed = true;
                return &slot;
            }
            resident += slot.pixels->pixels.size();
        }
        if (uploads >= 4) return &slot;
        ++uploads;
        slot.texture.reset(create());
        if (!slot.texture) {
            slot.failed = true;
            return &slot;
        }
        slot.texture->AttachResource(slot.pixels->pixels.data(), slot.pixels->width, slot.pixels->height);
        return &slot;
    }
};
} // namespace screenshots
