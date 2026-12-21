#include "dll/screenshot_format.h"
#include "dll/screenshot_library.h"
#include "dll/screenshot_worker.h"
#include <cassert>
#include <limits>

using namespace screenshots;

int main()
{
    using F = InGameOverlay::ScreenshotDataFormat_t;
    using namespace ScreenshotFormat;
    uint8_t bytes[]{0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 0};
    InGameOverlay::ScreenshotCallbackParameter_t c{1, 2, 4, 6, bytes, F::B8G8R8A8};
    assert(ConvertToRGBA(&c) == std::vector<uint8_t>({255,0,0,255,0,0,255,255}));
    c.Pitch = 3;
    assert(!Valid(c) && ConvertToRGBA(&c).empty());
    c.Pitch = 4;
    c.Format = F::Unknown;
    assert(!Valid(c));
    using Hook = InGameOverlay::RendererHookType_t;
    const std::vector<uint8_t> red{255,0,0,255};
    uint16_t color = 0xf800;
    c = {1, 1, 2, 2, &color, F::B5G6R5};
    assert(ConvertToRGBA(&c, 4, false, Hook::DirectX11) == red);
    color = 0x001f;
    assert(ConvertToRGBA(&c, 4, false, Hook::Vulkan) == red);
    c.Format = F::B5G5R5A1;
    color = 0x7c00;
    assert(ConvertToRGBA(&c, 4, false, Hook::DirectX12) == red);
    color = 0x003e;
    assert(ConvertToRGBA(&c, 4, false, Hook::Vulkan) == red);
    c = {1, 1, 3, 3, bytes, F::R8G8B8};
    assert(ConvertToRGBA(&c, 4, false, Hook::DirectX9) == red);
    float pixel[]{0.25f, 0.5f, 2.f, 1.f};
    c = {1, 1, 16, 16, pixel, F::R32G32B32A32_FLOAT};
    const auto linear = ConvertToRGBA(&c);
    assert(linear[0] < linear[1] && linear[1] < linear[2] && linear[2] < 255 && linear[3] == 255);
    uint16_t half[]{0x3400,0x3800,0x4000,0x3c00};
    c = {1, 1, 8, 8, half, F::R16G16B16A16_FLOAT};
    assert(ConvertToRGBA(&c) == linear);
    uint32_t packed = 512 | (512 << 10) | (512 << 20);
    c = {1, 1, 4, 4, &packed, F::R10G10B10A2};
    assert(ConvertToRGBA(&c)[0] == 128 && ConvertToRGBA(&c, 4, true)[0] > 200);
    assert(!valid_size(-1, 10) && !valid_size(32768, 32768));

    // Synthetic images and metadata only, in a disposable test directory.
    const auto dir = fs::current_path() / ("screenshot-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(dir));
    Image input{320,80,std::vector<uint8_t>(320*80*4, 255)};
    auto cropped = crop(input, {0, 10, 64, 42});
    assert(cropped->width == 64 && cropped->height == 32 && !crop(input, {1, 1, 0, 0}));
    // Keep a slow job in flight and check interactive work can overtake
    // queued thumbnails without changing FIFO order for captures.
    {
        Worker w;
        std::promise<void> started, release;
        std::vector<int> order;
        auto blocker = w.submit([&]{ started.set_value(); release.get_future().wait(); });
        started.get_future().wait();
        auto thumb = w.submit([&]{ order.push_back(1); }, 0, Worker::Priority::thumbnail);
        auto normal = w.submit([&]{ order.push_back(2); });
        auto full = w.submit([&]{ order.push_back(3); }, 0, Worker::Priority::preview);
        release.set_value();
        w.stop(true);
        assert(order == std::vector<int>({3,1,2}));
    }
    Worker worker;
    assert(!worker.submit([]{}, Worker::budget + 1).valid());
    auto first = worker.submit([&]{ return save(dir, "test", input); });
    auto second = worker.submit([&]{ return save(dir, "test", input, 2, cropped.get()); });
    worker.stop(true);
    auto a = first.get(), b = second.get();
    assert(a && b && a.file.name != b.file.name);
    assert(scan(dir).size() == 2 && fs::exists(dir / "vr" / b.file.name));
    const auto thumb = load(dir / a.file.name, true);
    assert(thumb && thumb->width == 160 && thumb->height == 40);
    assert(!read_image(dir / a.file.name, 80, 320));
    auto stale = a.file;
    stale.bytes += 1;
    assert(!screenshots::remove(dir, stale).removed);
    assert(screenshots::remove(dir, a.file).cleaned);
    assert(!screenshots::remove(dir, a.file).removed);
    assert(screenshots::remove(dir, b.file).cleaned);
    assert(fs::remove(dir / "vr") && fs::remove(dir));
}
