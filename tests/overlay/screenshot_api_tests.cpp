// Link with the real screenshot API, supplying just the callback and storage adapters.
#include "dll/steam_screenshots.h"
#include <cassert>

std::recursive_mutex global_mutex;
namespace fs = std::filesystem;
static unsigned requested{};
static std::vector<ScreenshotReady_t> saved;
SteamCallBacks::SteamCallBacks(SteamCallResults *) {}
void SteamCallBacks::addCBResult(int id, void *data, unsigned int)
{
    if (id == ScreenshotRequested_t::k_iCallback) ++requested;
    if (id == ScreenshotReady_t::k_iCallback) saved.push_back(*static_cast<ScreenshotReady_t *>(data));
}
void RunEveryRunCB::add(void (*fn)(void *), void *obj) { cbs.push_back({fn, obj}); }
void RunEveryRunCB::remove(void (*)(void *), void *) { cbs.clear(); }
void RunEveryRunCB::run() const { for (const auto &cb : cbs) cb.function(cb.object); }
Local_Storage::Local_Storage(const std::string &path) : save_directory(path) {}
std::string Local_Storage::get_path(std::string) { return save_directory; }

int main()
{
    const auto root = fs::current_path() / "screenshot-api-test";
    assert(fs::create_directory(root));
    RunEveryRunCB pump;
    Local_Storage storage(root.u8string());
    SteamCallBacks callbacks(nullptr);
    {
        Steam_Screenshots api(&storage, &callbacks, &pump);
        api.attach(true);
        api.HookScreenshots(true);
        api.TriggerScreenshot();
        pump.run();
        assert(requested == 1 && !api.take_request());
        api.HookScreenshots(false);
        api.TriggerScreenshot();
        assert(api.take_request() && !api.take_request());
        uint8_t rgb[]{1,2,3,4,5,6};
        assert(!api.WriteScreenshot(nullptr,6,2,1));
        assert(!api.WriteScreenshot(rgb,5,2,1));
        auto h = api.WriteScreenshot(rgb,6,2,1);
        assert(h && api.SetLocation(h,"before saving"));
        auto wait_for = [&](size_t count) {
            for (int i = 0; i < 1000 && saved.size() < count; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                pump.run();
            }
            assert(saved.size() == count);
        };
        wait_for(1);
        assert(saved[0].m_hLocal == h && saved[0].m_eResult == k_EResultOK);
        auto first = api.take_notifications();
        assert(first.size() == 1 && first[0]);
        const auto src = api.directory() / first[0].file.name;
        const auto input = src.u8string();
        assert(fs::exists(fs::path(src).replace_extension(".json")));
        assert(!api.AddScreenshotToLibrary(input.c_str(), nullptr, 1, 2));
        auto v = api.AddVRScreenshotToLibrary(k_EVRScreenshotType_Stereo, input.c_str(), input.c_str());
        assert(v && v != h);
        assert(screenshots::remove(api.directory(), first[0].file).cleaned);
        assert(!api.SetLocation(h,"already deleted"));
        wait_for(2);
        auto pair = api.take_notifications();
        assert(pair.size() == 1 && pair[0].vr_type == 2 && saved[1].m_hLocal == v);
        assert(fs::exists(api.directory() / "vr" / pair[0].file.name));
        assert(api.TagPublishedFile(v, 42));
        const auto vr_preview = api.directory() / pair[0].file.name;
        const auto original = fs::last_write_time(vr_preview);
        fs::last_write_time(vr_preview, original - std::chrono::seconds(1));
        assert(!api.SetLocation(v,"replaced"));
        fs::last_write_time(vr_preview, original);
        assert(screenshots::remove(api.directory(), pair[0].file).cleaned);
        assert(fs::remove(api.directory() / "vr") && fs::remove(api.directory()));
        api.capture_failed();
        wait_for(3);
        assert(saved[2].m_eResult != k_EResultOK);
    }
    assert(fs::remove(root));
}
