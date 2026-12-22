#include "overlay/screenshot_gallery.h"
#include "overlay/screenshot_view.h"
#include <cassert>
#include "common_helpers/atomic_file.hpp"
#include <thread>
#include <chrono>

using namespace screenshots;
using namespace std::chrono_literals;

static int allocations{}, attachments{}, released{}, frame{};
struct Texture : InGameOverlay::RendererResource_t {
    const uint8_t *data{};
    int created{};
    Texture() { ++allocations; }
    void Delete() override { ++released; delete this; }
    bool IsLoaded() const override { return !!data; }
    bool HasAttachedResource() const override { return !!data; }
    uint64_t GetResourceId() override { return data && frame >= created + 3 ? 17 : 0; }
    uint32_t Width() const override { return 1; }
    uint32_t Height() const override { return 1; }
    void AttachResource(const void *p, uint32_t, uint32_t) override {
        ++attachments;
        assert(!data);
        data = static_cast<const uint8_t *>(p);
        created = frame;
    }
    void ClearAttachedResource() override { data = nullptr; }
    void Unload(bool) override { data = nullptr; }
};

static void preview_zoom()
{
    const auto almost_equal = [](float a, float b) { return std::abs(a - b) < .001f; };
    for (const auto fit : {PreviewRect::fit(800, 600, 1920, 1080), PreviewRect::fit(800, 600, 300, 900)}) {
        PreviewView view;
        view.wheel(fit, 1, 0, 0); // Outside the image.
        assert(view.zoom() == 1.f);
        const float x = fit.x + .81f * fit.w, y = fit.y + .14f * fit.h;
        for (const float steps : {1.f, .5f, 3.f, -1.f, 40.f}) {
            view.wheel(fit, steps, x, y);
            const auto r = view.bounds(fit);
            assert(almost_equal(x, r.x + .81f * r.w) && almost_equal(y, r.y + .14f * r.h));
        }
        assert(view.zoom() == PreviewView::max_zoom);
        view.pan(fit, 99999, -99999);
        auto r = view.bounds(fit);
        assert(almost_equal(r.x, fit.x) && almost_equal(r.y + r.h, fit.y + fit.h));
        view.pan(fit, -99999, 99999);
        r = view.bounds(fit);
        assert(almost_equal(r.x + r.w, fit.x + fit.w) && almost_equal(r.y, fit.y));
        view.wheel(fit, -80, x, y);
        r = view.bounds(fit);
        assert(view.zoom() == 1.f && r.x == fit.x && r.y == fit.y);
        view.zoom_at(fit, 2.f, 400, 300);
        const auto resized = view.bounds(PreviewRect::fit(480, 330, fit.w, fit.h));
        assert(almost_equal(resized.x + resized.w / 2, 240) && almost_equal(resized.y + resized.h / 2, 165));
    }
}

int main()
{
    preview_zoom();
    const auto root = fs::current_path() / ("gallery-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto dir = root / "screenshots";
    Image image{1,1,{1,2,3,255}};
    for (int i = 0; i < 30; ++i) assert(save(dir, "test" + std::to_string(i), image));
    std::string first, second;
    {
        Gallery gallery;
        for (; frame < 1000; ++frame) {
            assert(gallery.poll(dir, true, true) == Notice::none);
            int visible = 0;
            for (size_t i = 0; i < gallery.size(); ++i) {
                auto *slot = gallery.image(gallery.at(i).name, true, []{ return new Texture; });
                if (slot && slot->id()) ++visible;
            }
            if (visible == 30) break;
            std::this_thread::sleep_for(2ms);
        }
        assert(frame < 1000 && allocations == 30 && attachments == 30);
        first = gallery.at(0).name;
        second = gallery.adjacent(first, 1);
        assert(gallery.adjacent(second, -1) == first);
        gallery.reverse();
        assert(gallery.at(29).name == first);
        gallery.toggle_favorite(first);
        gallery.selected.insert(second);
        gallery.filter(true);
        assert(gallery.selected.empty());
        assert(gallery.size() == 1 && gallery.at(0).name == first);
        auto *preview = gallery.image(first, false, []{ return new Texture; });
        auto *pin = gallery.image(first, false, []{ return new Texture; });
        assert(preview == pin);
        gallery.remember({PinState{first,20,30,200,80,.7f,{0,0,1,1}}});
        auto extra = save(dir, "more", image);
        gallery.add(extra.file);
        assert(attachments == 30 && gallery.size() == 1);
        gallery.filter(false);
        assert(gallery.size() == 31 && gallery.find(extra.file.name));
        gallery.shutdown();
    }
    assert(released == allocations);
    {
        Gallery gallery;
        for (int i = 0; i < 1000 && !gallery.initialized(); ++i) {
            gallery.poll(dir, false, true);
            std::this_thread::sleep_for(2ms);
        }
        assert(gallery.size() == 31 && gallery.newest() && gallery.favorite(first));
        assert(gallery.restored.size() == 1 && gallery.restored[0].name == first && gallery.restored[0].opacity == .7f);
        gallery.confirmation.push_back(*gallery.find(second));
        gallery.reverse();
        assert(gallery.confirm_delete());
        for (int i = 0; i < 1000 && gallery.busy(); ++i) {
            gallery.poll(dir, false, true);
            std::this_thread::sleep_for(2ms);
        }
        assert(gallery.size() == 30 && !gallery.find(second) && gallery.find(first));

        // A changed file cannot be deleted with an earlier confirmation.
        auto target = *gallery.find(first);
        gallery.confirmation.push_back(target);
        fs::last_write_time(dir / first, target.stamp - 10s);
        assert(gallery.confirm_delete());
        bool failed = false;
        for (int i = 0; i < 1000 && (gallery.busy() || gallery.refreshing()); ++i) {
            if (gallery.poll(dir, false, true) == Notice::delete_failed) failed = true;
            std::this_thread::sleep_for(2ms);
        }
        assert(failed && gallery.find(first) && fs::exists(dir / first));

        // Exiting immediately after confirming should still remove the file
        // and its saved pin/favorite, including with pin restoration disabled.
        gallery.poll(dir, false, false);
        gallery.confirmation.push_back(*gallery.find(first));
        assert(gallery.confirm_delete());
        gallery.shutdown();
    }
    assert(!fs::exists(dir / first));
    const auto state = root / "screenshot_gallery.json";
    const auto content = atomic_file::read(state);
    assert(content && content->find(first) == std::string::npos);
    assert(atomic_file::write(state, "not json"));
    {
        Gallery gallery;
        bool warned = false;
        for (int i = 0; i < 1000 && !gallery.initialized(); ++i) {
            if (gallery.poll(dir, true, true) == Notice::settings_failed) warned = true;
            std::this_thread::sleep_for(2ms);
        }
        assert(gallery.size() == 29 && warned);
        gallery.reverse();
        gallery.shutdown();
        assert(atomic_file::read(state) == "not json");
    }
    for (const auto &f : scan(dir)) assert(screenshots::remove(dir, f).removed);
    assert(fs::remove(dir));
    assert(fs::remove(root / "screenshot_gallery.json"));
    assert(fs::remove(root));
}
