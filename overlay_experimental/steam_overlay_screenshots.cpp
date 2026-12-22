#ifdef EMU_OVERLAY

#include "overlay/steam_overlay.h"
#include "overlay/screenshot_labels.h"
#include "overlay/steam_overlay_translations.h"
#include "dll/steam_screenshots.h"
#include "dll/screenshot_format.h"
#include <algorithm>
#include <array>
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
    preview_view = {};
    preview_crop_mode = preview_delete_pending = false;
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
    ImGui::SetNextWindowBgAlpha(1.0f);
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
        ImGui::SetNextWindowBgAlpha(1.0f);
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
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
    if (preview_crop_mode) flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;
    if (!ImGui::BeginPopupModal(title, &open, flags)) {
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
    float zoom = preview_view.zoom();
    if (id && preview_crop_mode) {
        const bool selected = preview_crop_rect.z > preview_crop_rect.x && preview_crop_rect.w > preview_crop_rect.y;
        ImGui::BeginDisabled(!selected);
        if (ImGui::Button(text.save_crop)) {
            const auto &r = preview_crop_rect;
            const screenshots::Crop area{int(r.x), int(r.y), int(std::ceil(r.z)), int(std::ceil(r.w))};
            const auto stem = screenshots::timestamp(settings->overlay_appearance.screenshot_datetime_format);
            if (screenshot_api->submit(stem + "_crop", image->pixels.size(),
                [image, area]{ return screenshots::crop(*image, area); }))
                preview_crop_mode = false;
            else
                screenshot_notice(screenshots::Notice::failed);
        }
        same_line_if_fits(text.pin_crop);
        if (ImGui::Button(text.pin_crop)) {
            add_pin(preview_screenshot_path, preview_crop_rect);
            preview_crop_mode = false;
        }
        ImGui::EndDisabled();
        same_line_if_fits(translationCancel[current_language]);
        if (ImGui::Button(translationCancel[current_language])) preview_crop_mode = false;
    } else if (id && !preview_delete_pending) {
        if (ImGui::Button(translationPin[current_language])) add_pin(preview_screenshot_path);
        same_line_if_fits(text.copy);
        if (ImGui::Button(text.copy) && !gallery.copy(image)) screenshot_notice(screenshots::Notice::copy_failed);
        same_line_if_fits(translationCrop[current_language]);
        if (ImGui::Button(translationCrop[current_language])) {
            preview_crop_mode = true;
            preview_crop_drag = {};
            preview_crop_rect = {};
        }
        same_line_if_fits(text.fit);
        if (ImGui::Button(text.fit)) zoom = 1.f;
        if (ImGui::GetContentRegionAvail().x > 145.f) ImGui::SameLine();
        ImGui::SetNextItemWidth(125.f);
        ImGui::SliderFloat("##zoom", &zoom, 1.f, screenshots::PreviewView::max_zoom, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.zoom_hint);
    }

    ImGui::TextUnformatted(preview_crop_mode ? text.crop_hint : preview_screenshot_path.c_str());
    // The canvas owns dragging and scrolling. Native child scrolling would
    // also move the image on the frame after a wheel event.
    if (ImGui::BeginChild("##picture", {}, 0, ImGuiWindowFlags_NoScrollbar |
                          ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove)) {
        const auto canvas = ImGui::GetContentRegionAvail();
        if (!id) {
            ImGui::TextDisabled("%s", slot && slot->failed ? text.failed : "...");
        } else if (canvas.x > 0 && canvas.y > 0) {
            const auto origin = ImGui::GetCursorScreenPos();
            const auto fit = screenshots::PreviewRect::fit(canvas.x, canvas.y, float(image->width), float(image->height));
            if (!preview_delete_pending) {
                const auto &io = ImGui::GetIO();
                if (zoom != preview_view.zoom())
                    preview_view.zoom_at(fit, zoom, canvas.x * .5f, canvas.y * .5f);
                if (ImGui::IsWindowHovered() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    if (io.KeyCtrl) {
                        preview_view.wheel(fit, io.MouseWheel, io.MousePos.x - origin.x, io.MousePos.y - origin.y);
                    } else if (io.MouseWheel || io.MouseWheelH) {
                        const float step = 3.f * ImGui::GetFontSize();
                        preview_view.pan(fit, step * (io.KeyShift ? io.MouseWheel : io.MouseWheelH),
                                             step * (io.KeyShift ? 0.f : io.MouseWheel));
                    }
                }
                // During a crop the selection owns the left button. The wheel
                // still works, and the selection remains in source coordinates.
                if (!preview_crop_mode) {
                    ImGui::InvisibleButton("##pan", canvas);
                    if (preview_view.zoom() > 1.f) {
                        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
                            preview_view.pan(fit, io.MouseDelta.x, io.MouseDelta.y);
                    }
                }
            }
            const auto r = preview_view.bounds(fit);
            const ImVec2 pos(origin.x + r.x, origin.y + r.y);
            ImGui::GetWindowDrawList()->AddImage(id, pos, ImVec2(pos.x + r.w, pos.y + r.h));
            if (preview_crop_mode)
                render_crop_editor(preview_crop_rect, preview_crop_drag, id, image->width, image->height,
                                   pos, ImVec2(r.w, r.h));
        }
    }
    ImGui::EndChild();
    ImGui::EndPopup();
}

// -- Floating pinned screenshots --

// The image is the drag target. Save, pin and cancel controls live outside
// it so even a selection at the top-left corner can be adjusted.
void Steam_Overlay::render_crop_editor(ImVec4& rect, CropDragState& st, ImTextureID tex_id,
                                      uint32_t src_w, uint32_t src_h, ImVec2 img_min, ImVec2 img_size)
{
    if (!src_w || !src_h || img_size.x <= 0 || img_size.y <= 0) return;
    ImGui::SetCursorScreenPos(img_min);
    ImGui::InvisibleButton("##crop_area", img_size);

    const float w = float(src_w), h = float(src_h);
    const float sx = img_size.x / w, sy = img_size.y / h;
    const auto mouse = ImGui::GetMousePos();
    const float x = std::clamp((mouse.x - img_min.x) / sx, 0.f, w);
    const float y = std::clamp((mouse.y - img_min.y) / sy, 0.f, h);
    auto handles = [&] {
        const float left = img_min.x + rect.x * sx, right = img_min.x + rect.z * sx;
        const float top = img_min.y + rect.y * sy, bottom = img_min.y + rect.w * sy;
        const float cx = (left + right) * .5f, cy = (top + bottom) * .5f;
        return std::array<ImVec2, 8>{ImVec2(left, top), ImVec2(right, top), ImVec2(right, bottom),
            ImVec2(left, bottom), ImVec2(cx, top), ImVec2(right, cy), ImVec2(cx, bottom), ImVec2(left, cy)};
    };

    int hovered = -1;
    if (ImGui::IsItemHovered()) {
        hovered = 9; // Draw a new selection, including the first drag anywhere in the preview.
        if (rect.z > rect.x && rect.w > rect.y) {
            if (x >= rect.x && x <= rect.z && y >= rect.y && y <= rect.w) hovered = 8;
            const auto points = handles();
            for (int i = 0; i < 8; ++i) {
                if (std::abs(mouse.x - points[i].x) <= 5.f && std::abs(mouse.y - points[i].y) <= 5.f) {
                    hovered = i;
                    break;
                }
            }
        }
    }

    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        st.handle = hovered;
        if (hovered == 9) st.anchor = ImVec2(x, y);
        else if (hovered == 8) st.anchor = ImVec2(x - rect.x, y - rect.y);
        else st.anchor = ImVec2(hovered == 0 || hovered == 3 || hovered == 7 ? rect.z : rect.x,
                                hovered == 0 || hovered == 1 || hovered == 4 ? rect.w : rect.y);
    }
    const bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    if (!ImGui::IsItemActive() && !released) st.handle = -1;
    if (st.handle == 8) {
        const float width = rect.z - rect.x, height = rect.w - rect.y;
        const float left = std::clamp(x - st.anchor.x, 0.f, (std::max)(0.f, w - width));
        const float top = std::clamp(y - st.anchor.y, 0.f, (std::max)(0.f, h - height));
        rect = ImVec4(left, top, (std::min)(w, left + width), (std::min)(h, top + height));
    } else if (st.handle >= 0) {
        // Keep the opposite edge fixed even when dragging across it.
        const auto select_axis = [](float anchor, float cursor, float extent, float &lo, float &hi) {
            const float minimum = (std::min)(20.f, extent);
            lo = (std::min)(anchor, cursor);
            hi = (std::max)(anchor, cursor);
            if (hi - lo < minimum) {
                lo = std::clamp(cursor < anchor ? anchor - minimum : anchor, 0.f, extent - minimum);
                hi = lo + minimum;
            }
        };
        if (st.handle != 4 && st.handle != 6) select_axis(st.anchor.x, x, w, rect.x, rect.z);
        if (st.handle != 5 && st.handle != 7) select_axis(st.anchor.y, y, h, rect.y, rect.w);
    }
    if (released) st.handle = -1;
    switch (st.handle < 0 ? hovered : st.handle) {
        case 0: case 2: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE); break;
        case 1: case 3: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW); break;
        case 4: case 6: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS); break;
        case 5: case 7: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW); break;
        case 8: ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); break;
        default: break;
    }

    if (rect.z <= rect.x || rect.w <= rect.y) return;
    const auto points = handles();
    auto *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(img_min, ImVec2(img_min.x + img_size.x, img_min.y + img_size.y), IM_COL32(0, 0, 0, 140));
    draw->AddImage(tex_id, points[0], points[2], ImVec2(rect.x / w, rect.y / h), ImVec2(rect.z / w, rect.w / h));
    draw->AddRect(points[0], points[2], IM_COL32_WHITE, 0.f, 0, 2.f);
    for (const auto &point : points) {
        const ImVec2 lo(point.x - 4.f, point.y - 4.f), hi(point.x + 4.f, point.y + 4.f);
        draw->AddRectFilled(lo, hi, IM_COL32_WHITE);
        draw->AddRect(lo, hi, IM_COL32_BLACK);
    }
}

void Steam_Overlay::render_pinned_screenshot()
{
    if (pinned_screenshots.empty()) { pins_overlay_was_open = show_overlay; return; }

    ImGui::PushFont(font_default);

    const bool overlay_opened = show_overlay && !pins_overlay_was_open;
    pins_overlay_was_open = show_overlay;
    const auto &style = ImGui::GetStyle();
    const float title_h = ImGui::GetFrameHeight();
    const float controls_h = ImGui::GetFrameHeightWithSpacing();
    const auto button_width = [&](const char *label) {
        return ImGui::CalcTextSize(label).x + 2.f * style.FramePadding.x;
    };
    const float crop_width = show_overlay ? button_width(translationCrop[current_language]) : 0.f;
    const float min_width = show_overlay ? style.ItemSpacing.x + (std::max)(crop_width + 60.f,
        button_width(translationConfirm[current_language]) + button_width(translationCancel[current_language])) : 0.f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

    for (auto& pin : pinned_screenshots) {
        auto *slot = gallery_image(pin.path);
        if (!slot || slot->failed) {
            pin.open = false;
            screenshot_notice(screenshots::Notice::failed);
            continue;
        }
        const auto texture_id = slot->id();
        if (!texture_id) continue;
        const float width = float(slot->pixels->width), height = float(slot->pixels->height);
        if (!show_overlay && pin.crop_mode) {
            pin.crop_rect = pin.crop_rect_prev;
            pin.crop_mode = false;
        }
        const auto &r = pin.crop_rect;
        const bool cropped = !pin.crop_mode && r.z > r.x && r.w > r.y && r.z <= width && r.w <= height;
        const float src_w = cropped ? r.z - r.x : width;
        const float src_h = cropped ? r.w - r.y : height;
        const ImVec2 uv0 = cropped ? ImVec2(r.x / width, r.y / height) : ImVec2(0, 0);
        const ImVec2 uv1 = cropped ? ImVec2(r.z / width, r.w / height) : ImVec2(1, 1);
        const auto tint = IM_COL32(255, 255, 255, int(pin.opacity * 255.f));

        const bool first_frame = !pin.pos_set;
        if (first_frame) {
            if (!cropped) pin.crop_rect = {};
            if (!pin.restoring) {
                const float scale = (std::min)(1.f, kContextPinMaxDim / (std::max)(src_w, src_h));
                pin.size = ImVec2(src_w * scale, src_h * scale);
            }
            const auto display = ImGui::GetIO().DisplaySize;
            pin.pos.x = std::clamp(pin.pos.x, 0.f, (std::max)(0.f, display.x - 100.f));
            pin.pos.y = std::clamp(pin.pos.y, 0.f, (std::max)(0.f, display.y - 60.f));
            pin.pos_set = true;
        }

        // Draw exactly the same image rectangle with and without the controls.
        // During gameplay there is no window, padding, background or hit target.
        auto draw_image = [&](ImDrawList *draw, ImVec2 origin) {
            const auto fit = screenshots::PreviewRect::fit(pin.size.x, pin.size.y, src_w, src_h);
            const ImVec2 pos(origin.x + fit.x, origin.y + fit.y);
            draw->AddImage(texture_id, pos, ImVec2(pos.x + fit.w, pos.y + fit.h), uv0, uv1, tint);
            if (pin.crop_mode)
                render_crop_editor(pin.crop_rect, pin.crop_drag, texture_id, slot->pixels->width,
                                   slot->pixels->height, pos, ImVec2(fit.w, fit.h));
        };
        if (!show_overlay) {
            draw_image(ImGui::GetBackgroundDrawList(), ImVec2(pin.pos.x, pin.pos.y + title_h));
            continue;
        }

        char wnd_id[64];
        snprintf(wnd_id, sizeof(wnd_id), translationPinnedScreenshots[current_language],
                 (unsigned long long)pin.id);
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
        if (pin.crop_mode) flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;
        if (first_frame || overlay_opened || (!pin.crop_mode && !ImGui::IsMouseDown(ImGuiMouseButton_Left))) {
            // Fit to the resized image once the pointer is released. Round up
            // to avoid losing a pixel on every frame for fractional aspect ratios.
            const auto fit = screenshots::PreviewRect::fit(pin.size.x, pin.size.y, src_w, src_h);
            const float w = (std::max)(min_width, std::ceil((std::min)(fit.w, pin.size.x)));
            const float h = (std::max)(30.f, std::ceil((std::min)(fit.h, pin.size.y)));
            ImGui::SetNextWindowPos(ImVec2(pin.pos.x + (pin.size.x - w) * .5f,
                                           pin.pos.y + (pin.size.y - h) * .5f));
            ImGui::SetNextWindowSize(ImVec2(w, h + controls_h + title_h));
        }
        ImGui::SetNextWindowSizeConstraints(ImVec2(min_width, 30.f + controls_h + title_h), ImVec2(8192, 8192));
        if (ImGui::Begin(wnd_id, &pin.open, flags)) {
            if (overlay_opened || pin.focus_requested) {
                ImGui::SetWindowFocus(wnd_id);
                pin.focus_requested = false;
            }
            pin.pos = ImGui::GetWindowPos();
            const auto avail = ImGui::GetContentRegionAvail();
            pin.size = ImVec2(avail.x, (std::max)(1.f, avail.y - controls_h));
            const auto origin = ImGui::GetCursorScreenPos();
            draw_image(ImGui::GetWindowDrawList(), origin);
            ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + pin.size.y + style.ItemSpacing.y));
            if (pin.crop_mode) {
                if (ImGui::Button(translationConfirm[current_language])) pin.crop_mode = false;
                ImGui::SameLine();
                if (ImGui::Button(translationCancel[current_language])) {
                    pin.crop_rect = pin.crop_rect_prev;
                    pin.crop_mode = false;
                }
            } else {
                const char *opacity = translationOpacity[current_language];
                const float slider = avail.x - crop_width - style.ItemSpacing.x;
                const float label = ImGui::CalcTextSize(opacity).x + style.ItemInnerSpacing.x;
                const bool compact = slider < label + 60.f;
                ImGui::SetNextItemWidth(compact ? slider : slider - label);
                ImGui::SliderFloat(compact ? "##opacity" : opacity, &pin.opacity, .1f, 1.f, "%.2f",
                                   ImGuiSliderFlags_AlwaysClamp);
                if (compact && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", opacity);
                ImGui::SameLine();
                if (ImGui::Button(translationCrop[current_language])) {
                    pin.crop_rect_prev = pin.crop_rect;
                    pin.crop_drag = {};
                    pin.crop_mode = true;
                    if (!cropped) pin.crop_rect = ImVec4(0, 0, width, height);
                }
            }
        }
        ImGui::End();
    }
    ImGui::PopStyleVar(2);

    pinned_screenshots.erase(std::remove_if(pinned_screenshots.begin(), pinned_screenshots.end(),
        [](const auto &pin) { return !pin.open; }), pinned_screenshots.end());

    ImGui::PopFont();
}


#endif
