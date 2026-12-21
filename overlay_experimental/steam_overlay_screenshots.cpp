#ifdef EMU_OVERLAY

#include "overlay/steam_overlay.h"
#include "overlay/screenshot_labels.h"
#include "overlay/steam_overlay_translations.h"
#include "dll/steam_screenshots.h"
#include "dll/screenshot_format.h"
#include <algorithm>
#include <cmath>

void Steam_Overlay::poll_screenshot_hotkey()
{
    if (!settings->enable_screenshot || screenshot_keys.empty()) return;
    if (!PlaytimeCounter::game_focused()) {
        screenshot_key_held = true;
        return;
    }

    using Key = InGameOverlay::ToggleKey;
    const bool down = std::all_of(screenshot_keys.begin(), screenshot_keys.end(), [](Key key) {
#ifdef _WIN32
        int vk;
        switch (key) {
        case Key::SHIFT: vk = VK_SHIFT; break;
        case Key::CTRL:  vk = VK_CONTROL; break;
        case Key::ALT:   vk = VK_MENU; break;
        case Key::TAB:   vk = VK_TAB; break;
        default:
            if (key < Key::F1 || key > Key::F12) return false;
            vk = VK_F1 + int(key) - int(Key::F1);
        }
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
#else
        switch (key) {
        case Key::SHIFT: return ImGui::GetIO().KeyShift;
        case Key::CTRL:  return ImGui::GetIO().KeyCtrl;
        case Key::ALT:   return ImGui::GetIO().KeyAlt;
        case Key::TAB:   return ImGui::IsKeyDown(ImGuiKey_Tab);
        default: return key >= Key::F1 && key <= Key::F12 &&
            ImGui::IsKeyDown(ImGuiKey(ImGuiKey_F1 + int(key) - int(Key::F1)));
        }
#endif
    });
    // Exactly one request per press. Holding the key while starting or
    // switching back to the game must not produce an unintended screenshot.
    if (down && !screenshot_key_held) screenshot_api->TriggerScreenshot();
    screenshot_key_held = down;
}

// -- Screenshot capture callback --
void Steam_Overlay::on_screenshot_captured(const InGameOverlay::ScreenshotCallbackParameter_t* screenshot, void* userParameter)
{
    auto *self = static_cast<Steam_Overlay *>(userParameter);
    if (!self->screenshot_in_flight.exchange(false)) return;
    if (!screenshot || !ScreenshotFormat::Valid(*screenshot)) {
        self->screenshot_api->capture_failed();
        return;
    }
    try {
        // The driver releases the mapped buffer when this callback returns.
        auto info = *screenshot;
        info.Pitch = info.Width * info.PixelSize;
        const size_t size = size_t(info.Pitch) * info.Height;
        if (size > screenshots::Worker::budget) {
            self->screenshot_api->capture_failed();
            return;
        }
        auto bytes = std::make_shared<std::vector<uint8_t>>(size);
        const auto *src = static_cast<const uint8_t *>(info.Data);
        for (size_t y = 0; y < info.Height; ++y)
            std::memcpy(bytes->data() + y * info.Pitch, src + y * screenshot->Pitch, info.Pitch);
        info.Data = bytes->data();
        const auto name = screenshots::timestamp(self->settings->overlay_appearance.screenshot_datetime_format);
        const auto renderer = self->_renderer->GetRendererHookType();
        const auto id = self->screenshot_api->submit(name, size, [bytes, info, renderer, hdr10 = self->settings->screenshot_hdr10] {
            auto image = std::make_shared<screenshots::Image>();
            image->width = info.Width;
            image->height = info.Height;
            image->pixels = ScreenshotFormat::ConvertToRGBA(&info, 4, hdr10, renderer);
            return image;
        });
        if (!id) self->screenshot_api->capture_failed();
    } catch (const std::exception &) {
        self->screenshot_api->capture_failed();
    }
}

void Steam_Overlay::process_captured_screenshots()
{
    const auto now = std::chrono::steady_clock::now();
    if (screenshot_in_flight && now - screenshot_requested_at > std::chrono::seconds(5) &&
        screenshot_in_flight.exchange(false)) screenshot_api->capture_failed();
    if (_renderer && !screenshot_in_flight && screenshot_api->take_request()) {
        screenshot_requested_at = now;
        screenshot_in_flight = true;
        _renderer->TakeScreenshot(InGameOverlay::ScreenshotType_t::BeforeOverlay);
    }
    screenshot_notice(gallery.poll(screenshot_api->directory(), show_overlay && show_screenshots_window,
                                   settings->remember_pinned_screenshots));
    for (const auto &state : gallery.restored) {
        PinnedScreenshot pin{};
        pin.id = next_pin_id++;
        pin.path = state.name;
        pin.restoring = true;
        pin.pos = ImVec2(state.x, state.y);
        pin.size = ImVec2(state.w, state.h);
        pin.opacity = state.opacity;
        pin.crop_rect = ImVec4(state.crop[0], state.crop[1], state.crop[2], state.crop[3]);
        pinned_screenshots.push_back(std::move(pin));
    }
    for (const auto &name : gallery.removed) {
        pinned_screenshots.erase(std::remove_if(pinned_screenshots.begin(), pinned_screenshots.end(),
            [&](const auto &pin){ return pin.path == name; }), pinned_screenshots.end());
        if (preview_screenshot_path == name) set_preview({});
    }
    for (auto &saved : screenshot_api->take_notifications()) {
        if (saved) {
            submit_notification(notification_type::screenshot, translationScreenshotSaved[current_language] + saved.file.name);
            gallery.add(std::move(saved.file));
        } else {
            screenshot_notice(screenshots::Notice::failed);
        }
    }
}

void Steam_Overlay::screenshot_notice(screenshots::Notice notice)
{
    using screenshots::Notice;
    const auto &text = screenshots::labels(current_language);
    const char *msg = nullptr;
    switch (notice) {
        case Notice::none: return;
        case Notice::failed: msg = text.failed; break;
        case Notice::copied: msg = text.copied; break;
        case Notice::copy_failed: msg = text.copy_failed; break;
        case Notice::delete_failed: msg = text.delete_failed; break;
        case Notice::cleanup_failed: msg = text.cleanup_failed; break;
        case Notice::settings_failed: msg = text.settings_failed; break;
    }
    if (msg) submit_notification(notification_type::screenshot, msg);
}

screenshots::Cache::Slot *Steam_Overlay::gallery_image(const std::string &name, bool is_thumbnail)
{
    return gallery.image(name, is_thumbnail, [this]{ return _renderer->CreateResource(); });
}

void Steam_Overlay::add_pin(const std::string &name, ImVec4 crop)
{
    PinnedScreenshot pin{};
    pin.id = next_pin_id++;
    pin.path = name;
    pin.focus_requested = true;
    pin.crop_rect = crop;
    const float offset = float(pinned_screenshots.size() % 8) * 24.f;
    pin.pos = ImVec2(100.f + offset, 100.f + offset);
    pinned_screenshots.push_back(std::move(pin));
}

void Steam_Overlay::remember_pins()
{
    if (!settings->remember_pinned_screenshots || !gallery.initialized()) return;
    std::vector<screenshots::PinState> states;
    states.reserve(pinned_screenshots.size());
    for (const auto &pin : pinned_screenshots) {
        // Do not overwrite a restored layout with a placeholder while decoding.
        if (!pin.pos_set && !pin.restoring) return;
        const auto &r = pin.crop_mode ? pin.crop_rect_prev : pin.crop_rect;
        states.push_back({pin.path, pin.pos.x, pin.pos.y, pin.size.x, pin.size.y,
                          pin.opacity, {r.x, r.y, r.z, r.w}});
    }
    gallery.remember(std::move(states));
}

void Steam_Overlay::set_preview(std::string name)
{
    if (preview_delete_pending) gallery.confirmation.clear();
    preview_screenshot_path = std::move(name);
    preview_zoom = 1.f;
    preview_crop_mode = save_crop_mode = preview_delete_pending = false;
    preview_crop_rect = {};
    preview_crop_drag = {};
}

void Steam_Overlay::render_gallery_grid()
{
    const auto &text = screenshots::labels(current_language);
    if (!gallery.size()) {
        ImGui::TextDisabled("%s", gallery.refreshing() ? "..." :
            (gallery.only_favorites ? text.empty : translationNoScreenshotsYet[current_language]));
        return;
    }
    const auto gap = ImGui::GetStyle().ItemSpacing;
    const float available = ImGui::GetContentRegionAvail().x;
    const int columns = std::max(1, int((available + gap.x) / (160.f + gap.x)));
    const float width = std::max(1.f, std::floor((available + gap.x) / columns) - gap.x);
    const float height = std::floor(width * 9.f / 16.f);
    const float stride = height + gap.y + ImGui::GetFrameHeightWithSpacing();
    const int rows = int((gallery.size() + columns - 1) / columns);
    std::string toggle;
    ImGuiListClipper clipper;
    clipper.Begin(rows, stride);
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const auto start = ImGui::GetCursorScreenPos();
            for (int col = 0; col < columns; ++col) {
                const size_t index = size_t(row) * columns + col;
                if (index >= gallery.size()) break;
                const auto &file = gallery.at(index);
                const auto &name = file.name;
                const auto t = gallery_image(name, true);
                const auto id = t ? t->id() : 0;
                const bool favorite = gallery.favorite(name);
                bool selected = gallery.selected.count(name) != 0;
                const ImVec2 pos(start.x + col * (width + gap.x), start.y);
                const ImVec2 end(pos.x + width, pos.y + height);
                ImGui::SetCursorScreenPos(pos);
                ImGui::PushID(name.c_str());
                if (ImGui::InvisibleButton("##preview", ImVec2(width, height))) {
                    set_preview(name);
                    preview_open_active = true;
                }
                const bool hovered = ImGui::IsItemHovered();
                if (hovered) ImGui::SetTooltip("%s", name.c_str());
                auto *draw = ImGui::GetWindowDrawList();
                draw->AddRectFilled(pos, end, ImGui::GetColorU32(ImGuiCol_FrameBg));
                if (id) {
                    const float w = float(t->pixels->width), h = float(t->pixels->height);
                    const float scale = std::min(width / w, height / h);
                    const ImVec2 corner(pos.x + (width - w * scale) * .5f, pos.y + (height - h * scale) * .5f);
                    draw->AddImage(id, corner, ImVec2(corner.x + w * scale, corner.y + h * scale));
                } else {
                    draw->AddText(ImVec2(pos.x + width * .5f - 6, pos.y + height * .5f - 8),
                        ImGui::GetColorU32(ImGuiCol_TextDisabled), t && t->failed ? "!" : "...");
                }
                if (selected || hovered)
                    draw->AddRect(pos, end, ImGui::GetColorU32(selected ? ImGuiCol_CheckMark : ImGuiCol_ButtonHovered), 0, 0, 2.f);
                if (ImGui::BeginPopupContextItem("##actions")) {
                    if (ImGui::MenuItem(favorite ? text.unfavorite : text.favorite)) toggle = name;
                    if (ImGui::MenuItem(translationPin[current_language])) add_pin(name);
                    if (ImGui::MenuItem(translationDelete[current_language], nullptr, false, !gallery.busy())) {
                        gallery.confirmation = {file};
                        show_delete_confirmation = true;
                    }
                    ImGui::EndPopup();
                }

                ImGui::SetCursorScreenPos(ImVec2(pos.x, end.y + gap.y));
                if (ImGui::Checkbox("##select", &selected)) {
                    if (selected) gallery.selected.insert(name);
                    else gallery.selected.erase(name);
                }
                ImGui::SameLine();
                const float button = ImGui::GetFrameHeight();
                const auto label = ImGui::GetCursorScreenPos();
                draw->PushClipRect(label, ImVec2(end.x - button - gap.x, label.y + button), true);
                draw->AddText(ImVec2(label.x, label.y + ImGui::GetStyle().FramePadding.y),
                    ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
                draw->PopClipRect();
                ImGui::SetCursorScreenPos(ImVec2(end.x - button, end.y + gap.y));
                if (ImGui::Button(favorite ? "*" : "+", ImVec2(button, button))) toggle = name;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", favorite ? text.unfavorite : text.favorite);
                ImGui::PopID();
            }
            ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + stride - gap.y));
            ImGui::Dummy(ImVec2(0, 0));
        }
        // Prefetch one row, leaving all other thumbnails on disk.
        const size_t after = size_t(clipper.DisplayEnd) * columns;
        for (size_t i = after; i < std::min(gallery.size(), after + columns); ++i)
            gallery_image(gallery.at(i).name, true);
    }
    if (!toggle.empty()) gallery.toggle_favorite(toggle);
}

// Keep toolbar buttons available when the window is narrow or the font is large.
static void same_line_if_fits(const char *label)
{
    const auto &style = ImGui::GetStyle();
    const float needed = style.ItemSpacing.x + ImGui::CalcTextSize(label).x + style.FramePadding.x * 2;
    if (ImGui::GetItemRectMax().x + needed <= ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
        ImGui::SameLine();
}

void Steam_Overlay::render_gallery_window()
{
    if (!show_screenshots_window) return;
    const auto &text = screenshots::labels(current_language);
    const auto display = ImGui::GetIO().DisplaySize;
    ImGui::PushFont(font_default);
    const auto colors = apply_global_style_color();
    ImGui::SetNextWindowSizeConstraints(ImVec2(360, 250), ImVec2(std::max(360.f, display.x), std::max(250.f, display.y)));
    ImGui::SetNextWindowSize(ImVec2(std::min(780.f, display.x * .85f), std::min(540.f, display.y * .85f)), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(translationScreenshots[current_language], &show_screenshots_window)) {
        ImGui::BeginDisabled(!gallery.initialized());
        if (ImGui::Button(gallery.newest() ? text.newest : text.oldest)) gallery.reverse();
        bool favorites = gallery.only_favorites;
        same_line_if_fits(text.favorites);
        if (ImGui::Checkbox(text.favorites, &favorites)) gallery.filter(favorites);
        ImGui::SameLine();
        ImGui::TextDisabled("(%zu)", gallery.size());
        ImGui::EndDisabled();
        same_line_if_fits(translationOpenFolder[current_language]);
        if (ImGui::Button(translationOpenFolder[current_language])) {
            const auto &dir = screenshot_api->directory();
            std::error_code ec;
            if (!dir.empty()) std::filesystem::create_directories(dir, ec);
            auto open = ImGui::GetPlatformIO().Platform_OpenInShellFn;
            if (dir.empty() || ec || !open || !open(ImGui::GetCurrentContext(), dir.u8string().c_str()))
                submit_notification(notification_type::screenshot, text.folder_failed);
        }
        if (!pinned_screenshots.empty()) {
            same_line_if_fits(translationUnpinAll[current_language]);
            if (ImGui::Button(translationUnpinAll[current_language])) pinned_screenshots.clear();
        }
        if (!gallery.selected.empty()) {
            same_line_if_fits(translationDeleteSelected[current_language]);
            ImGui::BeginDisabled(gallery.busy());
            if (ImGui::Button(translationDeleteSelected[current_language])) {
                gallery.confirmation.clear();
                for (const auto &name : gallery.selected)
                    if (const auto *file = gallery.find(name)) gallery.confirmation.push_back(*file);
                show_delete_confirmation = !gallery.confirmation.empty();
            }
            ImGui::EndDisabled();
        }
        ImGui::Separator();
        if (ImGui::BeginChild("##thumbnails")) render_gallery_grid();
        ImGui::EndChild();

        const char *confirm = translationConfirmDelete[current_language];
        if (show_delete_confirmation) {
            show_delete_confirmation = false;
            ImGui::OpenPopup(confirm);
        }
        if (ImGui::BeginPopupModal(confirm, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const bool single = gallery.confirmation.size() == 1;
            ImGui::TextUnformatted(single ? translationDeleteThisScreenshot[current_language]
                                          : translationDeleteAllScelectedScreenshots[current_language]);
            if (single) ImGui::TextUnformatted(gallery.confirmation.front().name.c_str());
            else ImGui::Text("(%zu)", gallery.confirmation.size());
            if (ImGui::Button(translationYes[current_language])) {
                if (!gallery.confirm_delete()) screenshot_notice(screenshots::Notice::delete_failed);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button(translationNo[current_language])) {
                gallery.confirmation.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        render_screenshot_preview();
    }
    ImGui::End();
    ImGui::PopStyleColor(colors);
    ImGui::PopFont();
}

void Steam_Overlay::render_screenshot_preview()
{
    const char *title = translationScreenshotPreview[current_language];
    if (preview_open_active) {
        ImGui::OpenPopup(title);
        preview_open_active = false;
    }
    if (!ImGui::IsPopupOpen(title)) return;
    const auto display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(display.x * .82f, display.y * .82f), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(360, 250), ImVec2(std::max(display.x, 360.f), std::max(display.y, 250.f)));
    bool open = true;
    if (!ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoCollapse)) {
        if (!open) set_preview({});
        return;
    }
    const auto &text = screenshots::labels(current_language);
    if (preview_screenshot_path.empty()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    if (preview_delete_pending) {
        ImGui::TextUnformatted(translationDeleteThisScreenshot[current_language]);
        same_line_if_fits(translationYes[current_language]);
        if (ImGui::Button(translationYes[current_language])) {
            if (gallery.confirm_delete()) {
                set_preview({});
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }
            screenshot_notice(screenshots::Notice::delete_failed);
            preview_delete_pending = false;
        }
        ImGui::SameLine();
        if (ImGui::Button(translationNo[current_language])) {
            gallery.confirmation.clear();
            preview_delete_pending = false;
        }
    } else if (!preview_crop_mode) {
        ImGui::BeginDisabled(gallery.size() < 2);
        if (ImGui::Button(translationPrev[current_language])) set_preview(gallery.adjacent(preview_screenshot_path, -1));
        ImGui::SameLine();
        if (ImGui::Button(translationNext[current_language])) set_preview(gallery.adjacent(preview_screenshot_path, 1));
        ImGui::EndDisabled();
        const auto *label = gallery.favorite(preview_screenshot_path) ? text.unfavorite : text.favorite;
        same_line_if_fits(label);
        if (ImGui::Button(label)) gallery.toggle_favorite(preview_screenshot_path);
        same_line_if_fits(translationDelete[current_language]);
        ImGui::BeginDisabled(gallery.busy());
        if (ImGui::Button(translationDelete[current_language])) {
            if (auto *file = gallery.find(preview_screenshot_path)) {
                gallery.confirmation = {*file};
                preview_delete_pending = true;
            }
        }
        ImGui::EndDisabled();
    }
    const auto *slot = gallery_image(preview_screenshot_path);
    const auto id = slot ? slot->id() : 0;
    const auto image = slot ? slot->pixels : nullptr;
    if (id && !preview_delete_pending && !preview_crop_mode) {
        if (ImGui::Button(translationPin[current_language])) add_pin(preview_screenshot_path);
        same_line_if_fits(text.copy);
        if (ImGui::Button(text.copy) && !gallery.copy(image)) screenshot_notice(screenshots::Notice::copy_failed);
        same_line_if_fits(text.pin_crop);
        const bool pin_crop = ImGui::Button(text.pin_crop);
        same_line_if_fits(text.save_crop);
        const bool save_crop = ImGui::Button(text.save_crop);
        if (pin_crop || save_crop) {
            save_crop_mode = save_crop;
            preview_crop_mode = true;
            preview_crop_drag = {};
            preview_crop_rect = ImVec4(image->width * .1f, image->height * .1f, image->width * .9f, image->height * .9f);
        }
        same_line_if_fits(text.fit);
        if (ImGui::Button(text.fit)) preview_zoom = 1.f;
        if (ImGui::GetContentRegionAvail().x > 145.f) ImGui::SameLine();
        ImGui::SetNextItemWidth(125.f);
        ImGui::SliderFloat("##zoom", &preview_zoom, 1.f, 5.f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    }

    ImGui::TextUnformatted(preview_screenshot_path.c_str());
    const bool zoomed = !preview_crop_mode && preview_zoom > 1.f;
    if (ImGui::BeginChild("##picture", {}, 0, zoomed ? ImGuiWindowFlags_HorizontalScrollbar : ImGuiWindowFlags_NoScrollbar)) {
        if (!id) {
            ImGui::TextDisabled("%s", slot && slot->failed ? text.failed : "...");
        } else {
            const auto view = ImGui::GetWindowSize();
            const auto zoom = zoomed ? preview_zoom : 1.f;
            const auto scale = zoom * std::min(view.x / image->width, view.y / image->height);
            const ImVec2 size(image->width * scale, image->height * scale);
            if (!zoomed) {
                ImGui::SetScrollX(0);
                ImGui::SetScrollY(0);
            }
            ImGui::SetCursorPos(ImVec2(std::max(0.f, (view.x - size.x) / 2),
                                       std::max(0.f, (view.y - size.y) / 2)));
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            ImGui::Image(id, size);
            if (preview_crop_mode) {
                const auto action = render_crop_editor(preview_crop_rect, preview_crop_drag, id,
                                                       image->width, image->height, pos, size);
                if (action == CropAction::Confirm) {
                    const auto &r = preview_crop_rect;
                    if (save_crop_mode) {
                        const screenshots::Crop area{int(r.x), int(r.y), int(std::ceil(r.z)), int(std::ceil(r.w))};
                        const auto stem = screenshots::timestamp(settings->overlay_appearance.screenshot_datetime_format);
                        if (!screenshot_api->submit(stem + "_crop", image->pixels.size(),
                            [image, area]{ return screenshots::crop(*image, area); }))
                            screenshot_notice(screenshots::Notice::failed);
                    } else {
                        add_pin(preview_screenshot_path, r);
                    }
                }
                if (action != CropAction::Active) preview_crop_mode = save_crop_mode = false;
            }
        }
    }
    ImGui::EndChild();
    ImGui::EndPopup();
}

// -- Floating pinned screenshots --

// Render the crop-rectangle editor overlay. The caller renders the FULL
// image with UV (0,0)-(1,1) at img_min/img_size before calling this. This
// function draws:
//   1) a dim layer over the whole image,
//   2) the image AGAIN, clipped to the selection rect, so the selection
//      region looks "un-dimmed" while everything else is darkened,
//   3) a bright border and 8 drag handles,
//   4) a small toolbar with Confirm and Cancel buttons.
// `tex_id` is the texture's GPU resource ID used for step 2.
// `rect` is in source-pixel coordinates and is mutated in place. Returns
// Active until the user clicks Confirm or Cancel.
Steam_Overlay::CropAction Steam_Overlay::render_crop_editor(
    ImVec4& rect, CropDragState& st,
    ImTextureID tex_id,
    uint32_t src_w, uint32_t src_h,
    ImVec2 img_min, ImVec2 img_size)
{
    const float kMinCropPx = std::min({20.f, float(src_w), float(src_h)});
    constexpr float kHandlePx = 8.0f;
    constexpr float kHandleHit = 10.0f;     // generous hit area for handles

    if (src_w == 0 || src_h == 0 || img_size.x <= 0 || img_size.y <= 0)
        return CropAction::Active;

    // Helper: convert source pixel coords -> screen rect
    auto src_to_screen = [&](ImVec4 r) -> ImVec4 {
        float sx = img_size.x / (float)src_w;
        float sy = img_size.y / (float)src_h;
        return ImVec4(img_min.x + r.x * sx,
                      img_min.y + r.y * sy,
                      img_min.x + r.z * sx,
                      img_min.y + r.w * sy);
    };
    // Helper: convert screen point -> source pixel coords
    auto screen_to_src = [&](ImVec2 p) -> ImVec2 {
        float sx = (float)src_w / img_size.x;
        float sy = (float)src_h / img_size.y;
        return ImVec2((p.x - img_min.x) * sx,
                      (p.y - img_min.y) * sy);
    };
    // Helper: clamp rect to image bounds
    auto clamp_rect = [&](ImVec4 r) -> ImVec4 {
        // When clamping x/y to 0, shift z/w by the same delta so the rect
        // keeps its original width/height instead of collapsing to the
        // minimum size.  This prevents a visible "collapse" when the user
        // body-drags the selection off the left or top edge.
        if (r.x < 0) {
            r.z -= r.x;     // r.x is negative, so this adds |r.x| to r.z
            r.x = 0;
        }
        if (r.y < 0) {
            r.w -= r.y;     // r.y is negative, so this adds |r.y| to r.w
            r.y = 0;
        }
        if (r.z > (float)src_w) r.z = (float)src_w;
        if (r.w > (float)src_h) r.w = (float)src_h;
        // Enforce minimum size
        if (r.z - r.x < kMinCropPx) {
            float c = (r.x + r.z) * 0.5f;
            r.x = std::max(0.0f, c - kMinCropPx * 0.5f);
            r.z = std::min((float)src_w, r.x + kMinCropPx);
        }
        if (r.w - r.y < kMinCropPx) {
            float c = (r.y + r.w) * 0.5f;
            r.y = std::max(0.0f, c - kMinCropPx * 0.5f);
            r.w = std::min((float)src_h, r.y + kMinCropPx);
        }
        return r;
    };

    ImDrawList* dl = ImGui::GetWindowDrawList();

    // 1) Dim overlay over the whole image
    dl->AddRectFilled(img_min,
                      ImVec2(img_min.x + img_size.x, img_min.y + img_size.y),
                      IM_COL32(0, 0, 0, 140));

    // 2) Selection rect (clamped, drawn in screen coords)
    rect = clamp_rect(rect);
    ImVec4 sel_screen = src_to_screen(rect);
    ImVec2 s0(sel_screen.x, sel_screen.y);
    ImVec2 s1(sel_screen.z, sel_screen.w);

    // Redraw the image in the selection area so the dim layer doesn't
    // cover it. UV is mapped from the source's crop region.
    if (tex_id) {
        ImVec2 uv0(rect.x / (float)src_w, rect.y / (float)src_h);
        ImVec2 uv1(rect.z / (float)src_w, rect.w / (float)src_h);
        dl->AddImage(tex_id, s0, s1, uv0, uv1,
                     IM_COL32(255, 255, 255, 255));
    } else {
        // Fallback: just a translucent white wash so the user can see the
        // selection area is "different" from the dim surroundings.
        dl->AddRectFilled(s0, s1, IM_COL32(255, 255, 255, 30));
    }
    // Border
    dl->AddRect(s0, s1, IM_COL32(255, 255, 255, 255), 0.0f, 0, 2.0f);

    // 3) 8 handles (4 corners + 4 edge midpoints)
    ImVec2 corners[8] = {
        ImVec2(s0.x, s0.y),                 // 0: TL
        ImVec2(s1.x, s0.y),                 // 1: TR
        ImVec2(s1.x, s1.y),                 // 2: BR
        ImVec2(s0.x, s1.y),                 // 3: BL
        ImVec2((s0.x + s1.x) * 0.5f, s0.y), // 4: T
        ImVec2(s1.x, (s0.y + s1.y) * 0.5f), // 5: R
        ImVec2((s0.x + s1.x) * 0.5f, s1.y), // 6: B
        ImVec2(s0.x, (s0.y + s1.y) * 0.5f), // 7: L
    };
    for (int i = 0; i < 8; ++i) {
        dl->AddRectFilled(
            ImVec2(corners[i].x - kHandlePx * 0.5f, corners[i].y - kHandlePx * 0.5f),
            ImVec2(corners[i].x + kHandlePx * 0.5f, corners[i].y + kHandlePx * 0.5f),
            IM_COL32(255, 255, 255, 255));
        dl->AddRect(
            ImVec2(corners[i].x - kHandlePx * 0.5f, corners[i].y - kHandlePx * 0.5f),
            ImVec2(corners[i].x + kHandlePx * 0.5f, corners[i].y + kHandlePx * 0.5f),
            IM_COL32(0, 0, 0, 255), 0.0f, 0, 1.0f);
    }

    // 4) Toolbar (Confirm/Cancel) â€” rendered directly in the parent window
    //    (no separate child window) to avoid input-routing issues where
    //    clicks on the image get intercepted by the parent window's title
    //    bar or the toolbar steals focus.  The background is drawn first
    //    (via the draw list) so the buttons render on top of it.
    const float tb_fp_x = 6.0f, tb_fp_y = 4.0f;
    const float tb_gap = ImGui::GetStyle().ItemSpacing.x;
    const ImVec2 confirm_sz = ImGui::CalcTextSize(translationConfirm[current_language]);
    const ImVec2 cancel_sz  = ImGui::CalcTextSize(translationCancel[current_language]);
    const float tb_w = (confirm_sz.x + tb_fp_x * 2) + tb_gap
                     + (cancel_sz.x  + tb_fp_x * 2);
    const float tb_h = std::max(confirm_sz.y, cancel_sz.y) + tb_fp_y * 2;
    const ImVec2 tb_tl = img_min;
    const ImVec2 tb_br(tb_tl.x + tb_w, tb_tl.y + tb_h);

    // Draw background rounded rect BEFORE buttons so they stack on top
    dl->AddRectFilled(tb_tl, tb_br, IM_COL32(0, 0, 0, 178), 4.0f);

    // Render buttons into the parent window at the toolbar position
    ImGui::SetCursorScreenPos(tb_tl);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(tb_fp_x, tb_fp_y));
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.15f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(1, 1, 1, 0.25f));
    ImGui::PushStyleColor(ImGuiCol_Text,          ImVec4(1, 1, 1, 1));

    CropAction action = CropAction::Active;
    if (ImGui::Button(translationConfirm[current_language])) {
        action = CropAction::Confirm;
    }
    ImGui::SameLine();
    if (ImGui::Button(translationCancel[current_language])) {
        action = CropAction::Cancel;
    }

    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();

    ImVec2 toolbar_min = tb_tl;
    ImVec2 toolbar_max = tb_br;

    // 5) Mouse input â€” skip clicks that fall inside the toolbar so the
    //    Confirm/Cancel buttons aren't treated as crop drags.
    ImVec2 mouse = ImGui::GetMousePos();
    bool mouse_in_toolbar = mouse.x >= toolbar_min.x && mouse.x <= toolbar_max.x
                         && mouse.y >= toolbar_min.y && mouse.y <= toolbar_max.y;
    bool mouse_in_image = ImGui::IsWindowHovered() && !mouse_in_toolbar
                       && mouse.x >= img_min.x && mouse.x <= img_min.x + img_size.x
                       && mouse.y >= img_min.y && mouse.y <= img_min.y + img_size.y;
    bool mouse_down = ImGui::IsMouseDown(0);
    bool mouse_clicked = ImGui::IsMouseClicked(0);

    // Determine which handle (if any) the mouse is over
    int hit_handle = -1;
    if (mouse_in_image) {
        for (int i = 0; i < 8; ++i) {
            if (fabsf(mouse.x - corners[i].x) <= kHandleHit * 0.5f
             && fabsf(mouse.y - corners[i].y) <= kHandleHit * 0.5f) {
                hit_handle = i;
                break;
            }
        }
    }
    st.handle_hover = hit_handle;

    // Cursor feedback based on what's being hovered
    if (st.dragging) {
        if (st.handle == 8) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        else if (st.handle >= 0 && st.handle <= 3) {
            // Diagonal resize cursors
            int diag = (st.handle == 0 || st.handle == 2) ? 0 : 1;
            ImGui::SetMouseCursor(diag == 0 ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);
        } else if (st.handle >= 4 && st.handle <= 7) {
            ImGui::SetMouseCursor((st.handle == 4 || st.handle == 6)
                ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
        }
    } else if (hit_handle >= 0) {
        if (hit_handle <= 3) {
            int diag = (hit_handle == 0 || hit_handle == 2) ? 0 : 1;
            ImGui::SetMouseCursor(diag == 0 ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);
        } else if (hit_handle >= 4 && hit_handle <= 7) {
            ImGui::SetMouseCursor((hit_handle == 4 || hit_handle == 6)
                ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
        }
    } else if (mouse_in_image && mouse.x >= s0.x && mouse.x <= s1.x
            && mouse.y >= s0.y && mouse.y <= s1.y) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    if (!st.dragging) {
        if (mouse_clicked && mouse_in_image) {
            if (hit_handle >= 0) {
                // Start handle drag
                st.dragging = true;
                st.handle = hit_handle;
                st.start = mouse;
                // Anchor: for corners, opposite corner. For edges, we
                // preserve the opposite edge automatically by only mutating
                // the dragged edge in the drag code below, so anchor isn't
                // needed for edges.
                if (hit_handle == 0) st.anchor = ImVec2(rect.z, rect.w);
                else if (hit_handle == 1) st.anchor = ImVec2(rect.x, rect.w);
                else if (hit_handle == 2) st.anchor = ImVec2(rect.x, rect.y);
                else if (hit_handle == 3) st.anchor = ImVec2(rect.z, rect.y);
            } else if (mouse.x >= s0.x && mouse.x <= s1.x
                    && mouse.y >= s0.y && mouse.y <= s1.y) {
                // Start body move
                st.dragging = true;
                st.handle = 8;
                ImVec2 src_mouse = screen_to_src(mouse);
                st.anchor = ImVec2(src_mouse.x - rect.x, src_mouse.y - rect.y);
            } else {
                // Click outside selection: start a fresh draw anchored at the
                // click. The user drags to define the area.
                ImVec2 src_mouse = screen_to_src(mouse);
                st.dragging = true;
                st.handle = 9;  // 9 = initial-draw mode
                rect = ImVec4(src_mouse.x, src_mouse.y, src_mouse.x, src_mouse.y);
                st.anchor = src_mouse;
            }
        }
    } else {
        // In-progress drag
        if (!mouse_down) {
            st.dragging = false;
            st.handle = -1;
        } else if (st.handle == 8) {
            // Body move
            ImVec2 src_mouse = screen_to_src(mouse);
            float w = rect.z - rect.x;
            float h = rect.w - rect.y;
            float nx = src_mouse.x - st.anchor.x;
            float ny = src_mouse.y - st.anchor.y;
            rect = ImVec4(nx, ny, nx + w, ny + h);
        } else if (st.handle == 9) {
            // Initial draw
            ImVec2 src_mouse = screen_to_src(mouse);
            rect = ImVec4(st.anchor.x, st.anchor.y, src_mouse.x, src_mouse.y);
            // Normalize in case the user drags right-to-left or bottom-to-top
            if (rect.z < rect.x) std::swap(rect.x, rect.z);
            if (rect.w < rect.y) std::swap(rect.y, rect.w);
        } else {
        // Handle drag. Corners (0-3) use the stored anchor; edges (4-7)
        // mutate only the dragged edge and preserve the rest of the rect.
        ImVec2 src_mouse = screen_to_src(mouse);
        float ax = st.anchor.x, ay = st.anchor.y;
        float mx = src_mouse.x, my = src_mouse.y;
        switch (st.handle) {
            case 0: rect = ImVec4(mx, my, ax, ay); break; // TL drag
            case 1: rect = ImVec4(ax, my, mx, ay); break; // TR drag
            case 2: rect = ImVec4(ax, ay, mx, my); break; // BR drag
            case 3: rect = ImVec4(mx, ay, ax, my); break; // BL drag
            case 4: rect = ImVec4(rect.x, my, rect.z, rect.w); break; // T
            case 5: rect = ImVec4(rect.x, rect.y, mx, rect.w); break; // R
            case 6: rect = ImVec4(rect.x, rect.y, rect.z, my); break; // B
            case 7: rect = ImVec4(mx, rect.y, rect.z, rect.w); break; // L
        }
        // Normalize in case the drag inverted the rect
        if (rect.z < rect.x) std::swap(rect.x, rect.z);
        if (rect.w < rect.y) std::swap(rect.y, rect.w);
        }
    }

    rect = clamp_rect(rect);
    return action;
}

void Steam_Overlay::render_pinned_screenshot()
{
    if (pinned_screenshots.empty()) { pins_overlay_was_open = show_overlay; return; }

    ImGui::PushFont(font_default);

    // Track overlay state transitions once â€” applies to all pin windows.
    auto &prev_overlay_state = pins_overlay_was_open;
    bool overlay_opened = show_overlay && !prev_overlay_state;
    prev_overlay_state = show_overlay;

    // Window-decoration overhead (needed for stable sizing)
    const float pad_x = 2.0f * ImGui::GetStyle().WindowPadding.x;
    const float pad_y = 2.0f * ImGui::GetStyle().WindowPadding.y;
    const float title_bar_h = show_overlay ? ImGui::GetFrameHeight() : 0;
    // Controls (separator + opacity slider) â€” accurately measured so no gap shows
    const float controls_h = ImGui::GetFrameHeightWithSpacing()        // slider + its trailing spacing
        + ImGui::GetStyle().ItemSpacing.y;                              // spacing above separator

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
    if (!show_overlay) {
        flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove
               | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar
               | ImGuiWindowFlags_NoScrollbar
               | ImGuiWindowFlags_NoBringToFrontOnFocus
               | ImGuiWindowFlags_NoFocusOnAppearing
               | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoNavInputs;
    } else {
        flags |= ImGuiWindowFlags_NoScrollbar;
    }

    // Phase 1: render each pin in its own window
    for (auto& pin : pinned_screenshots) {
        auto *slot = gallery_image(pin.path);
        if (!slot || slot->failed) {
            pin.open = false;
            screenshot_notice(screenshots::Notice::failed);
            continue;
        }
        const auto texture_id = slot->id();
        if (!texture_id) continue;
        pin.pixels_w = slot->pixels->width;
        pin.pixels_h = slot->pixels->height;
        if (!show_overlay && pin.crop_mode) {
            pin.crop_rect = pin.crop_rect_prev;
            pin.crop_mode = false;
        }
        if (!pin.pos_set) {
            if (pin.crop_rect.z > pin.pixels_w || pin.crop_rect.w > pin.pixels_h) pin.crop_rect = {};
            if (!pin.restoring) {
                float w = pin.crop_rect.z - pin.crop_rect.x, h = pin.crop_rect.w - pin.crop_rect.y;
                if (w <= 0 || h <= 0) { w = float(pin.pixels_w); h = float(pin.pixels_h); }
                const float scale = std::min(1.0f, kContextPinMaxDim / std::max(w, h));
                pin.size = ImVec2(w * scale, h * scale);
            }
            const auto display = ImGui::GetIO().DisplaySize;
            pin.pos.x = std::clamp(pin.pos.x, 0.f, std::max(0.f, display.x - 100.f));
            pin.pos.y = std::clamp(pin.pos.y, 0.f, std::max(0.f, display.y - 60.f));
        }

        char wnd_id[64];
        snprintf(wnd_id, sizeof(wnd_id), translationPinnedScreenshots[current_language],
                 (unsigned long long)pin.id);

        // Position (deferred until first manual move)
        bool first_frame = !pin.pos_set;

        // Always snap window to image display size when not actively resizing
        // (lets user resize while mouse is held, trims excess on release)
        bool mouse_down = ImGui::IsMouseDown(0);
        if (!mouse_down || first_frame) {
            ImVec2 img = pin.image_disp;
            bool valid = img.x >= 50.0f && img.y >= 30.0f;
            if (!valid && pin.pixels_w > 0 && pin.pixels_h > 0 && pin.size.x > 0 && pin.size.y > 0) {
                // Fallback: derive from pin.size via aspect ratio.
                // If no crop rect set, use the full image dimensions.
                float fw = (float)pin.pixels_w, fh = (float)pin.pixels_h;
                float crop_w = (pin.crop_rect.z > pin.crop_rect.x)
                             ? (pin.crop_rect.z - pin.crop_rect.x) : fw;
                float crop_h = (pin.crop_rect.w > pin.crop_rect.y)
                             ? (pin.crop_rect.w - pin.crop_rect.y) : fh;
                crop_w = std::max(1.0f, crop_w);
                crop_h = std::max(1.0f, crop_h);
                float s = std::min(pin.size.x / crop_w, pin.size.y / crop_h);
                img = ImVec2(crop_w * s, crop_h * s);
                valid = img.x >= 50.0f && img.y >= 30.0f;
            }
            if (!valid) {
                img = ImVec2(std::max(pin.size.x, 50.0f), std::max(pin.size.y, 30.0f));
            }

            // New outer window size after snap
            ImVec2 new_size = show_overlay
                ? ImVec2(img.x + pad_x, img.y + controls_h + pad_y + title_bar_h)
                : ImVec2(img.x + pad_x, img.y + pad_y);

            // Re-center window on the image so both left and right edges
            // adjust toward the image when the resize grip is released.
            // pin.size is the content area from the previous frame; the
            // previous outer size adds the same overhead we just applied.
            if (pin.size.x > 0 && pin.size.y > 0) {
                pin.pos.x += (pin.size.x - img.x) * 0.5f;
                pin.pos.y += (pin.size.y - img.y) * 0.5f;
            }

            ImGui::SetNextWindowPos(pin.pos, ImGuiCond_Always);

            // Hysteresis: only change window size when the difference is
            // meaningful (>0.5px).  The snap+rendering feedback loop
            // (SetNextWindowSize â†’ outer â†’ avail â†’ image_disp â†’ new_size)
            // can accumulate sub-pixel float error frame by frame,
            // causing continuous visible shrinking/growing.  Skipping
            // SetNextWindowSize when the change is negligible locks the
            // window to its current actual size and breaks the loop.
            if (first_frame ||
                pin.last_outer.x == 0.0f || pin.last_outer.y == 0.0f ||
                fabsf(new_size.x - pin.last_outer.x) > 0.5f ||
                fabsf(new_size.y - pin.last_outer.y) > 0.5f) {
                ImGui::SetNextWindowSize(new_size, ImGuiCond_Always);
            }
        } else {
            ImGui::SetNextWindowPos(pin.pos, first_frame
                ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
        }
        pin.pos_set = true;

        ImGui::SetNextWindowSizeConstraints(ImVec2(100, 60), ImVec2(8192, 8192));
        ImGui::SetNextWindowBgAlpha(pin.opacity);

        // In crop mode, prevent the user from accidentally moving/resizing the
        // pin window (window movement during drag-to-select is confusing).
        ImGuiWindowFlags crop_flags = flags;
        if (pin.crop_mode) {
            crop_flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;
        }

        if (ImGui::Begin(wnd_id, &pin.open, crop_flags)) {
            // Bring pin to front when requested (new pin, overlay opens)
            if (show_overlay && (overlay_opened || pin.focus_requested)) {
                ImGui::SetWindowFocus(wnd_id);
                pin.focus_requested = false;
            }

            ImVec2 avail = ImGui::GetContentRegionAvail();
            float image_avail_y = show_overlay ? avail.y - controls_h : avail.y;

            // Normalize crop_rect: (0,0,0,0) = no crop (show full image).
            // Non-zero but inverted rects are clamped to image bounds as a safety net.
            if (pin.crop_rect.z <= pin.crop_rect.x || pin.crop_rect.w <= pin.crop_rect.y) {
                if (pin.crop_rect.x != 0 || pin.crop_rect.y != 0 ||
                    pin.crop_rect.z != 0 || pin.crop_rect.w != 0) {
                    // Non-zero degenerate rect â€” clamp to bounds
                    pin.crop_rect.x = std::max(0.0f, std::min((float)pin.pixels_w,  pin.crop_rect.x));
                    pin.crop_rect.y = std::max(0.0f, std::min((float)pin.pixels_h,  pin.crop_rect.y));
                    pin.crop_rect.z = std::max(pin.crop_rect.x, std::min((float)pin.pixels_w,  pin.crop_rect.z));
                    pin.crop_rect.w = std::max(pin.crop_rect.y, std::min((float)pin.pixels_h,  pin.crop_rect.w));
                }
                // Zero rect (0,0,0,0) is left as-is â€” means "no crop"
            }

            // In crop_mode we render the FULL image so the user can see the source
            // to crop from; the dim overlay + selection rect is drawn on top.
            // Otherwise we render only the cropped region via UV mapping.
            // (0,0,0,0) crop_rect = no crop = show full image.
            bool has_crop = pin.crop_rect.z > pin.crop_rect.x
                         && pin.crop_rect.w > pin.crop_rect.y;
            float src_w = (pin.crop_mode || !has_crop) ? (float)pin.pixels_w
                                                       : (pin.crop_rect.z - pin.crop_rect.x);
            float src_h = (pin.crop_mode || !has_crop) ? (float)pin.pixels_h
                                                       : (pin.crop_rect.w - pin.crop_rect.y);
            ImVec2 uv0 = (pin.crop_mode || !has_crop) ? ImVec2(0, 0)
                                                       : ImVec2(pin.crop_rect.x / (float)pin.pixels_w,
                                                                pin.crop_rect.y / (float)pin.pixels_h);
            ImVec2 uv1 = (pin.crop_mode || !has_crop) ? ImVec2(1, 1)
                                                       : ImVec2(pin.crop_rect.z / (float)pin.pixels_w,
                                                                pin.crop_rect.w / (float)pin.pixels_h);

            // Draw image at correct aspect ratio within available space
            ImVec2 img_screen_pos = ImVec2(0, 0);
            ImVec2 img_screen_size = ImVec2(0, 0);
            if (pin.pixels_w > 0 && pin.pixels_h > 0 && avail.x > 0 && image_avail_y > 0
                && src_w > 0 && src_h > 0) {
                float scale = std::min(avail.x / src_w, image_avail_y / src_h);
                float disp_w = src_w * scale;
                float disp_h = src_h * scale;

                // Snap the constrained axis to the exact avail dimension to
                // prevent float-arithmetic drift: src_w * (avail.x / src_w)
                // may not equal avail.x exactly in IEEE 754, causing a tiny
                // sub-pixel error every frame that compounds.
                if (avail.x * src_h <= image_avail_y * src_w)
                    disp_w = avail.x;   // width-constrained
                else
                    disp_h = image_avail_y;  // height-constrained

                float off_x = (avail.x - disp_w) * 0.5f;
                if (off_x > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + off_x);

                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                dl->AddImage(texture_id, p0,
                    ImVec2(p0.x + disp_w, p0.y + disp_h),
                    uv0, uv1,
                    IM_COL32(255, 255, 255, (int)(pin.opacity * 255.0f)));
                ImGui::Dummy(ImVec2(disp_w, disp_h));

                // Track actual image display size for closed-state shrink-wrapping
                pin.image_disp = ImVec2(disp_w, disp_h);
                img_screen_pos = p0;
                img_screen_size = ImVec2(disp_w, disp_h);
            }

            if (pin.crop_mode) {
                if (img_screen_size.x > 0 && img_screen_size.y > 0
                    && pin.pixels_w > 0 && pin.pixels_h > 0) {
                    ImTextureID tex = texture_id;
                    CropAction act = render_crop_editor(pin.crop_rect, pin.crop_drag,
                        tex, pin.pixels_w, pin.pixels_h,
                        img_screen_pos, img_screen_size);
                    if (act == CropAction::Confirm) {
                        // Clamp the final rect to source bounds (clamp_rect is
                        // already called inside render_crop_editor, so this is
                        // a no-op safety net)
                        pin.crop_mode = false;
                        pin.focus_requested = false;
                        // Reset image_disp so the next frame recalculates the
                        // window size from the (now smaller) crop_rect instead
                        // of reusing the last crop-mode full-image size.
                        pin.image_disp = ImVec2(0, 0);
                    } else if (act == CropAction::Cancel) {
                        pin.crop_rect = pin.crop_rect_prev;
                        pin.crop_mode = false;
                    }
                }
            } else if (show_overlay) {
                ImGui::Separator();
                ImGui::SliderFloat(translationOpacity[current_language], &pin.opacity, 0.1f, 1.0f, "%.2f");
                ImGui::SameLine();
                if (ImGui::Button(translationCrop[current_language])) {
                    pin.crop_rect_prev = pin.crop_rect;
                    pin.crop_drag = {};
                    pin.crop_mode = true;
                    if (!has_crop) pin.crop_rect = ImVec4(0, 0, float(pin.pixels_w), float(pin.pixels_h));
                }
            }

            if (show_overlay) {
                pin.pos = ImGui::GetWindowPos();
                // Use the actual content region avail (from GetContentRegionAvail)
                // instead of deriving from outer size minus estimated overhead,
                // so there is zero mismatch between what the rendering sees
                // and what the snap uses for sizing and re-centering next frame.
                pin.size = ImVec2(avail.x, image_avail_y);
                if (pin.size.x < 50.0f) pin.size.x = 50.0f;
                if (pin.size.y < 30.0f) pin.size.y = 30.0f;
            } else {
                // Track position and size even with overlay closed so the first
                // overlay-on frame doesn't work with stale values.
                pin.pos = ImGui::GetWindowPos();
                pin.size = ImVec2(avail.x, avail.y);
            }
            // Record the actual window outer size for the next frame's
            // hysteresis comparison.  Must come after the window has been
            // fully sized and positioned by ImGui::Begin+SetNextWindowSize.
            pin.last_outer = ImGui::GetWindowSize();
        }
        ImGui::End();
    }

    pinned_screenshots.erase(std::remove_if(pinned_screenshots.begin(), pinned_screenshots.end(),
        [](const auto &pin) { return !pin.open; }), pinned_screenshots.end());

    ImGui::PopFont();
}


#endif
