#ifdef EMU_OVERLAY

// if you're wondering about text like: ##PopupAcceptInvite
// these are unique labels (keys) for each button/label/text,etc...
// ImGui uses the labels as keys, adding a suffic like "My Text##SomeKey"
// avoids confusing ImGui when another label has the same text "MyText"

#include "overlay/steam_overlay.h"
#include "overlay/achievement_effect.h"

#include <thread>
#include <string>
#include <sstream>
#include <ctime>
#include <cctype>
#include <utility>
#include <unordered_set>
#include <unordered_map>
#include <algorithm>
#include <sys/stat.h>
#include <cstdlib>  // std::system

#ifdef __WINDOWS__
#include <shellapi.h>
#endif

#include "InGameOverlay/RendererDetector.h"

#include "dll/dll.h"
#include "dll/settings_parser.h"
// translation
#include "overlay/steam_overlay_translations.h"
#include "overlay/playtime_labels.h"
static_assert(std::size(playtime_labels) == TRANSLATION_NUMBER_OF_LANGUAGES);
#include "overlay/vr_translations.h"
// fonts
#include "fonts/unifont.hpp"
// builtin audio
#include "overlay/notification.h"

#define URL_WINDOW_NAME "URL Window"

static constexpr int max_window_id = 10000;
static constexpr int base_notif_window_id  = 0 * max_window_id;
static constexpr int base_friend_window_id = 1 * max_window_id;
static constexpr int base_friend_item_id   = 2 * max_window_id;

// look for the column 'API language code' here: https://partner.steamgames.com/doc/store/localization/languages
static constexpr const char* valid_languages[] = {
    "english",
    "arabic",
    "bulgarian",
    "schinese",
    "tchinese",
    "czech",
    "danish",
    "dutch",
    "finnish",
    "french",
    "german",
    "greek",
    "hungarian",
    "italian",
    "japanese",
    "koreana",
    "norwegian",
    "polish",
    "portuguese",
    "brazilian",
    "romanian",
    "russian",
    "spanish",
    "latam",
    "swedish",
    "thai",
    "turkish",
    "ukrainian",
    "vietnamese",
    "croatian",
    "indonesian",
};


// ListBoxHeader() is deprecated and inlined inside <imgui.h>
// Helper to calculate size from items_count and height_in_items
static inline bool ImGuiHelper_BeginListBox(const char* label, int items_count) {
    int min_items = items_count < 7 ? items_count : 7;
    float height = ImGui::GetTextLineHeightWithSpacing() * (min_items + 0.25f) + ImGui::GetStyle().FramePadding.y * 2.0f;
    return ImGui::BeginListBox(label, ImVec2(0.0f, height));
}


void Steam_Overlay::overlay_run_callback(void* object)
{
    // PRINT_DEBUG_ENTRY();
    Steam_Overlay* _this = reinterpret_cast<Steam_Overlay*>(object);
    _this->steam_run_callback();
}

void Steam_Overlay::overlay_networking_callback(void* object, Common_Message* msg)
{
    Steam_Overlay* _this = reinterpret_cast<Steam_Overlay*>(object);
    _this->networking_msg_received(msg);
}

void Steam_Overlay::parse_key_combo()
{
    static const std::unordered_map<InGameOverlay::ToggleKey, std::string_view> KEYS_MAP {
        { InGameOverlay::ToggleKey::SHIFT, "shift" },
        { InGameOverlay::ToggleKey::CTRL,  "ctrl"  },
        { InGameOverlay::ToggleKey::ALT,   "alt"   },
        { InGameOverlay::ToggleKey::TAB,   "tab"   },
        { InGameOverlay::ToggleKey::F1,    "fn1"   },
        { InGameOverlay::ToggleKey::F2,    "fn2"   },
        { InGameOverlay::ToggleKey::F3,    "fn3"   },
        { InGameOverlay::ToggleKey::F4,    "fn4"   },
        { InGameOverlay::ToggleKey::F5,    "fn5"   },
        { InGameOverlay::ToggleKey::F6,    "fn6"   },
        { InGameOverlay::ToggleKey::F7,    "fn7"   },
        { InGameOverlay::ToggleKey::F8,    "fn8"   },
        { InGameOverlay::ToggleKey::F9,    "fn9"   },
        { InGameOverlay::ToggleKey::F10,   "fn10"  },
        { InGameOverlay::ToggleKey::F11,   "fn11"  },
        { InGameOverlay::ToggleKey::F12,   "fn12"  },
    };

    std::unordered_set<InGameOverlay::ToggleKey> keys_combo{};
    bool use_default = false;
    if (settings->overlay_toggle_keys.empty()) {
        use_default = true;
    } else {
        for (const auto &key_name : settings->overlay_toggle_keys) {
            auto key_it = std::find_if(KEYS_MAP.cbegin(), KEYS_MAP.cend(), [&key_name](decltype(*KEYS_MAP.cbegin()) const &item) {
                return common_helpers::str_cmp_insensitive(item.second, key_name);
            });
            if (KEYS_MAP.cend() != key_it) {
                keys_combo.insert(key_it->first);
            } else {
                use_default = true;
                PRINT_DEBUG("[X] Unknown key '%s', using default key combo Shift + Tab", key_name.c_str());
                break;
            }
        }
    }

    if (use_default) {
        toggle_keys = {
            InGameOverlay::ToggleKey::SHIFT, InGameOverlay::ToggleKey::TAB
        };
    } else {
        toggle_keys = std::vector<InGameOverlay::ToggleKey>(keys_combo.begin(), keys_combo.end());
    }
}

void Steam_Overlay::parse_screenshot_key_combo()
{
    static const std::unordered_map<InGameOverlay::ToggleKey, std::string_view> KEYS_MAP {
        { InGameOverlay::ToggleKey::SHIFT, "shift" },
        { InGameOverlay::ToggleKey::CTRL,  "ctrl"  },
        { InGameOverlay::ToggleKey::ALT,   "alt"   },
        { InGameOverlay::ToggleKey::TAB,   "tab"   },
        { InGameOverlay::ToggleKey::F1,    "fn1"   },
        { InGameOverlay::ToggleKey::F2,    "fn2"   },
        { InGameOverlay::ToggleKey::F3,    "fn3"   },
        { InGameOverlay::ToggleKey::F4,    "fn4"   },
        { InGameOverlay::ToggleKey::F5,    "fn5"   },
        { InGameOverlay::ToggleKey::F6,    "fn6"   },
        { InGameOverlay::ToggleKey::F7,    "fn7"   },
        { InGameOverlay::ToggleKey::F8,    "fn8"   },
        { InGameOverlay::ToggleKey::F9,    "fn9"   },
        { InGameOverlay::ToggleKey::F10,   "fn10"  },
        { InGameOverlay::ToggleKey::F11,   "fn11"  },
        { InGameOverlay::ToggleKey::F12,   "fn12"  },
    };

    std::unordered_set<InGameOverlay::ToggleKey> keys_combo{};
    bool use_default = false;
    if (settings->overlay_screenshot_keys.empty()) {
        use_default = true;
    } else {
        for (auto key_name : settings->overlay_screenshot_keys) {
            // Accept both F12 (the default INI spelling) and the legacy FN12.
            if (key_name.size() >= 2 && (key_name[0] == 'f' || key_name[0] == 'F') &&
                key_name[1] >= '0' && key_name[1] <= '9') key_name.insert(1, "n");
            auto key_it = std::find_if(KEYS_MAP.cbegin(), KEYS_MAP.cend(), [&key_name](decltype(*KEYS_MAP.cbegin()) const &item) {
                return common_helpers::str_cmp_insensitive(item.second, key_name);
            });
            if (KEYS_MAP.cend() != key_it) {
                keys_combo.insert(key_it->first);
            } else {
                use_default = true;
                PRINT_DEBUG("[X] Unknown screenshot key '%s', using default F12", key_name.c_str());
                break;
            }
        }
    }

    if (use_default) {
        screenshot_keys = {
            InGameOverlay::ToggleKey::F12
        };
    } else {
        screenshot_keys = std::vector<InGameOverlay::ToggleKey>(keys_combo.begin(), keys_combo.end());
    }
}

Steam_Overlay::Steam_Overlay(Settings* settings, Local_Storage *local_storage, SteamCallResults* callback_results, SteamCallBacks* callbacks, RunEveryRunCB* run_every_runcb, Networking* network, PlaytimeCounter* playtime_counter, Steam_Screenshots* screenshot_api) :
    settings(settings),
    local_storage(local_storage),
    callback_results(callback_results),
    callbacks(callbacks),
    run_every_runcb(run_every_runcb),
    network(network),
    playtime_counter(playtime_counter),
    screenshot_api(screenshot_api),
    stats(Steam_Overlay_Stats(settings))
{
    // don't even bother initializing the overlay
    if (settings->disable_overlay) return;

    renderer_hook_init_thread = common_helpers::KillableWorker(
        [this](void *){ return renderer_hook_proc(); },
        std::chrono::milliseconds(0),
        std::chrono::milliseconds(renderer_detector_polling_ms),
        [this] { return !setup_overlay_called; }
    );

    renderer_detector_delay_thread = common_helpers::KillableWorker(
        [this](void *){
            request_renderer_detector();
            renderer_hook_init_thread.start();
            return true;
        },
        std::chrono::milliseconds(settings->overlay_hook_delay_sec * 1000),
        std::chrono::milliseconds(0),
        [this] { return !setup_overlay_called; }
    );

    parse_key_combo();
    parse_screenshot_key_combo();
    parse_controller_toggle();
    strncpy(username_text, settings->get_local_name(), sizeof(username_text));

    // we need these copies to show the warning only once, then disable the flag
    // avoid manipulating settings->xxx
    this->warn_local_save =
        !settings->disable_overlay_warning_any && !settings->disable_overlay_warning_local_save && settings->overlay_warn_local_save;
    this->warn_bad_appid =
        !settings->disable_overlay_warning_any && !settings->disable_overlay_warning_bad_appid && settings->get_local_game_id().AppID() == 0;

    current_language = 0;
    const char *language = settings->get_overlay_language();

    show_user_info = settings->overlay_always_show_user_info;
    show_notification_history = settings->overlay_appearance.show_notification_history;
    show_achievements = settings->overlay_appearance.show_achievement_list;

    int i = 0;
    for (auto &lang : valid_languages) {
        if (common_helpers::str_cmp_insensitive(lang, language)) {
            current_language = i;
            break;
        }

        ++i;
    }

    this->network->setCallback(CALLBACK_ID_STEAM_MESSAGES, settings->get_local_steam_id(), &Steam_Overlay::overlay_networking_callback, this);
    this->run_every_runcb->add(&Steam_Overlay::overlay_run_callback, this);
}

Steam_Overlay::~Steam_Overlay()
{
    if (settings->disable_overlay) return;

    UnSetupOverlay();

    this->network->rmCallback(CALLBACK_ID_STEAM_MESSAGES, settings->get_local_steam_id(), &Steam_Overlay::overlay_networking_callback, this);
    this->run_every_runcb->remove(&Steam_Overlay::overlay_run_callback, this);
}

void Steam_Overlay::request_renderer_detector()
{
    PRINT_DEBUG_ENTRY();
    // request renderer detection
    InGameOverlay::DetectRenderer();
}

void Steam_Overlay::cleanup_renderer_hook()
{
    InGameOverlay::StopRendererDetection();
    InGameOverlay::FreeDetector();
}

bool Steam_Overlay::renderer_hook_proc()
{
    auto expiration_time = std::chrono::steady_clock::now() + std::chrono::seconds(settings->overlay_renderer_detector_timeout_sec);

    while (std::chrono::steady_clock::now() < expiration_time && InGameOverlay::DetectRenderer()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    // exit on failure
    bool final_chance = InGameOverlay::DetectRenderer();
    // again check for 'setup_overlay_called' to be extra sure that the overlay wasn't deinitialized
    if (!setup_overlay_called || final_chance) {
        PRINT_DEBUG("failed to detect renderer, overlay was set up=%i",
            (int)setup_overlay_called
        );
        cleanup_renderer_hook();
        return true;
    }

    // do a one time initialization
    // std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    _renderer = InGameOverlay::GetDetectedRenderer();
    cleanup_renderer_hook();
    if (!_renderer) { // is this even possible?
        PRINT_DEBUG("renderer hook was null!");
        return true;
    }
    PRINT_DEBUG("got renderer hook %p for '%s'", _renderer, _renderer->GetLibraryName());

    // note: make sure to load all relevant strings before creating the font(s), otherwise some glyphs ranges will be missing
    load_achievements_data();
    load_audio();
    create_fonts();

    // setup renderer callbacks
    auto overlay_toggle_callback = [this]() { open_overlay_hook(true); };
    _renderer->OverlayProc = [this]() { overlay_render_proc(); };
    _renderer->OverlayHookReady = [this](InGameOverlay::OverlayHookState state) {
        PRINT_DEBUG("hook state changed to <%i>", (int)state);
        overlay_state_hook(state == InGameOverlay::OverlayHookState::Ready || state == InGameOverlay::OverlayHookState::Reset);
    };

    bool started = _renderer->StartHook(overlay_toggle_callback, toggle_keys.data(), (int)toggle_keys.size(), &fonts_atlas);
    PRINT_DEBUG("started renderer hook (result=%i)", (int)started);

    // Register screenshot callback
    _renderer->SetScreenshotCallback(&Steam_Overlay::on_screenshot_captured, this);

    screenshot_api->attach(started);

    return true;
}

// note: make sure to load all relevant strings before creating the font(s), otherwise some glyphs ranges will be missing
static ImFont *add_achievement_font(ImFontAtlas &atlas, ImFontConfig config, float size,
                                    const std::string &custom, const std::string &general)
{
    config.SizePixels = size;
    config.MergeMode = false;
    const auto &path = custom.empty() ? general : custom;
    ImFont *primary = path.empty() ? nullptr : atlas.AddFontFromFileTTF(path.c_str(), size, &config);
    config.MergeMode = primary != nullptr;
    auto *fallback = atlas.AddFontFromMemoryCompressedTTF(unifont_compressed_data, unifont_compressed_size, size, &config);
    return primary ? primary : fallback;
}

void Steam_Overlay::create_fonts()
{
    PRINT_DEBUG_ENTRY();

    // disable rounding the texture height to the next power of two
    // see this: https://github.com/ocornut/imgui/blob/master/docs/FONTS.md#4-font-atlas-texture-fails-to-upload-to-gpu
    fonts_atlas.Flags |= ImFontAtlasFlags_NoPowerOfTwoHeight;

    float font_size = settings->overlay_appearance.font_size;
    float font_size_fps = settings->overlay_appearance.font_size_fps > 0.0f
        ? settings->overlay_appearance.font_size_fps
        : font_size;
    float font_size_ach_title = settings->overlay_appearance.font_size_ach_title > 0.0f
        ? settings->overlay_appearance.font_size_ach_title
        : font_size;
    float font_size_ach_desc = settings->overlay_appearance.font_size_ach_desc > 0.0f
        ? settings->overlay_appearance.font_size_ach_desc
        : font_size;

    font_cfg.FontDataOwnedByAtlas = false; // https://github.com/ocornut/imgui/blob/master/docs/FONTS.md#loading-font-data-from-memory
    font_cfg.PixelSnapH = true;
    font_cfg.OversampleH = 1;
    font_cfg.OversampleV = 1;
    font_cfg.SizePixels = font_size;
    // non-latin characters look ugly and squeezed without this horizontal spacing

    font_cfg.GlyphExtraAdvanceX = settings->overlay_appearance.font_glyph_extra_spacing_x;
    // font_cfg.GlyphExtraSpacing.x = settings->overlay_appearance.font_glyph_extra_spacing_x;
    // font_cfg.GlyphExtraSpacing.y = settings->overlay_appearance.font_glyph_extra_spacing_y;

    for (const auto &ach : achievements) {
        font_builder.AddText(ach.title.c_str());
        font_builder.AddText(ach.description.c_str());
    }
    for (int i = 0; i < TRANSLATION_NUMBER_OF_LANGUAGES; i++) {
        font_builder.AddText(translationChat[i]);
        font_builder.AddText(translationCopyId[i]);
        font_builder.AddText(translationTestAchievement[i]);
        font_builder.AddText(translationInvite[i]);
        font_builder.AddText(translationInviteAll[i]);
        font_builder.AddText(translationJoin[i]);
        font_builder.AddText(translationInvitedYouToJoinTheGame[i]);
        font_builder.AddText(translationAccept[i]);
        font_builder.AddText(translationRefuse[i]);
        font_builder.AddText(translationSend[i]);
        font_builder.AddText(translationUserPlaying[i]);
        const auto &time = playtime_labels[i];
        for (auto label : {time.active, time.paused, time.sessions, time.last, time.duration, time.error})
            font_builder.AddText(label);
        font_builder.AddText(translationTotalTime[i]);
        font_builder.AddText(translationTotalTimeText[i]);
        font_builder.AddText(translationRenderer[i]);
        font_builder.AddText(translationShowAchievements[i]);
        font_builder.AddText(translationSettings[i]);
        font_builder.AddText(translationHistory[i]);
		font_builder.AddText(translationScreenshots[i]);
        font_builder.AddText(translationFriends[i]);
        font_builder.AddText(translationNoNotification[i]);
        font_builder.AddText(translationClearAll[i]);
        font_builder.AddText(translationHistoryChat[i]);
        font_builder.AddText(translationHistoryInvite[i]);
        font_builder.AddText(translationHistoryAchievement[i]);
        font_builder.AddText(translationHistoryProgress[i]);
        font_builder.AddText(translationHistoryAutoInvite[i]);
        font_builder.AddText(translationHistoryScreenshot[i]);
        font_builder.AddText(translationAchievementWindow[i]);
        font_builder.AddText(translationListOfAchievements[i]);
        font_builder.AddText(translationAchievements[i]);
        font_builder.AddText(translationHiddenAchievement[i]);
        font_builder.AddText(translationShow[i]);
        font_builder.AddText(translationAchievedOn[i]);
        font_builder.AddText(translationUnlocked[i]);
        font_builder.AddText(translationNoUnlockedAchievements[i]);
        font_builder.AddText(translationLocked[i]);
        font_builder.AddText(translationAllAchievementsUnlocked[i]);
        font_builder.AddText(translationNotAchieved[i]);
        font_builder.AddText(translationGlobalSettingsWindow[i]);
        font_builder.AddText(translationGlobalSettingsWindowDescription[i]);
        font_builder.AddText(translationUsername[i]);
        font_builder.AddText(translationLanguage[i]);
        font_builder.AddText(translationSelectedLanguage[i]);
        font_builder.AddText(translationRestartTheGameToApply[i]);
        font_builder.AddText(translationSave[i]);
        font_builder.AddText(translationWarning[i]);
        font_builder.AddText(translationWarningDescription_badAppid[i]);
        font_builder.AddText(translationWarningDescription_localSave[i]);
        font_builder.AddText(translationSteamOverlayURL[i]);
        font_builder.AddText(translationClose[i]);
        font_builder.AddText(translationPlaying[i]);
		font_builder.AddText(translationScreenshotSaved[i]);
		font_builder.AddText(translationUnpinAll[i]);
		font_builder.AddText(translationDeleteSelected[i]);
		font_builder.AddText(translationOpenFolder[i]);
		font_builder.AddText(translationNoScreenshotsYet[i]);
		font_builder.AddText(translationDelete[i]);
		font_builder.AddText(translationScreenshotPreview[i]);
		font_builder.AddText(translationPrev[i]);
		font_builder.AddText(translationPin[i]);
		font_builder.AddText(translationCrop[i]);
		font_builder.AddText(translationNext[i]);
		font_builder.AddText(translationDeleteThisScreenshot[i]);
		font_builder.AddText(translationDeleteAllScelectedScreenshots[i]);
		font_builder.AddText(translationYes[i]);
		font_builder.AddText(translationNo[i]);
		font_builder.AddText(translationConfirmDelete[i]);
		font_builder.AddText(translationConfirm[i]);
		font_builder.AddText(translationCancel[i]);
		font_builder.AddText(translationPinnedScreenshots[i]);
		font_builder.AddText(translationOpacity[i]);
        font_builder.AddText(translationAutoAcceptFriendInvite[i]);
        font_builder.AddText(translationFpsCheckbox[i]);
        font_builder.AddText(translationFpsDisplay[i]);
        font_builder.AddText(translationFrametimeCheckbox[i]);
        font_builder.AddText(translationFrametimeDisplay[i]);
        font_builder.AddText(translationFrametimeUnitDisplay[i]);
        font_builder.AddText(translationPlaytimeCheckbox[i]);
        font_builder.AddText(translationPlaytimeDisplay[i]);
    }
    font_builder.AddRanges(fonts_atlas.GetGlyphRangesDefault());

    font_builder.BuildRanges(&ranges);
    font_cfg.GlyphRanges = ranges.Data;

    auto add_overlay_font = [this](float size, const std::string &custom_font = "") {
        return add_achievement_font(fonts_atlas, font_cfg, size, custom_font, settings->overlay_appearance.font_override);
    };

    font_notif = font_default = add_overlay_font(font_size);
    font_fps = add_overlay_font(font_size_fps);
    font_ach_title = add_overlay_font(font_size_ach_title, settings->overlay_appearance.font_override_ach_title);
    font_ach_desc = add_overlay_font(font_size_ach_desc, settings->overlay_appearance.font_override_ach_desc);
    stats.font = font_fps;

    bool res = fonts_atlas.IsBuilt();
    PRINT_DEBUG("isbuilt fonts atlas (result=%i)", (int)res);

    reset_LastError();
}

void Steam_Overlay::load_audio()
{
    PRINT_DEBUG_ENTRY();

    for (auto &kv : wav_files) {
        std::string file_path{};
        unsigned int file_size{};

        // try local location first, then try global location
        for (const auto &settings_path : { Local_Storage::get_game_settings_path(), local_storage->get_global_settings_path() }) {
            file_path = settings_path + Steam_Overlay::ACH_SOUNDS_FOLDER + PATH_SEPARATOR + kv.first;
            file_size = file_size_(file_path);
            if (file_size) break;
        }

        kv.second.clear();
        if (file_size) {
            kv.second.assign(file_size + 1, 0); // +1 because this will be treated as a null-terminated string later
            int read = Local_Storage::get_file_data(file_path, (char *)&kv.second[0], file_size);
            if (read <= 0) kv.second.clear();
            PRINT_DEBUG("loaded '%s' (read %i/%u bytes)", file_path.c_str(), read, file_size);
        }
    }
}

void Steam_Overlay::load_achievements_data()
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    Steam_User_Stats* steamUserStats = get_steam_client()->steam_user_stats;
    uint32 achievements_num = steamUserStats->GetNumAchievements();
    for (uint32 i = 0; i < achievements_num; ++i) {
        Overlay_Achievement ach{};
        ach.name = steamUserStats->GetAchievementName(i);
        ach.title = steamUserStats->GetAchievementDisplayAttribute(ach.name.c_str(), "name");
        ach.description = steamUserStats->GetAchievementDisplayAttribute(ach.name.c_str(), "desc");

        const char *hidden = steamUserStats->GetAchievementDisplayAttribute(ach.name.c_str(), "hidden");
        ach.hidden = hidden && hidden[0] == '1';

        ach.unlock_percentage = static_cast<float>(
            steamUserStats->GetAchievementUnlockPercentage(ach.name.c_str()));

        bool achieved = false;
        uint32 unlock_time = 0;
        if (steamUserStats->GetAchievementAndUnlockTime(ach.name.c_str(), &achieved, &unlock_time)) {
            ach.achieved = achieved;
            ach.unlock_time = unlock_time;
        } else {
            ach.achieved = false;
            ach.unlock_time = 0;
        }

        float pnMinProgress = 0, pnMaxProgress = 0;
        if (steamUserStats->GetAchievementProgressLimits(ach.name.c_str(), &pnMinProgress, &pnMaxProgress)) {
            ach.progress = (uint32)pnMinProgress;
            ach.max_progress = (uint32)pnMaxProgress;
        }

        if (ach.icon == nullptr) {
            ach.icon = _renderer->CreateResource();
        }
        if (ach.icon_gray == nullptr) {
            ach.icon_gray = _renderer->CreateResource();
        }

        achievements.emplace_back(ach);

        if (!setup_overlay_called) return;
    }

    PRINT_DEBUG("count=%u, loaded=%zu", achievements_num, achievements.size());
    achievement_order.dirty = true;
    vr_dashboard_list_dirty = true;

}

// called initially and when window size is updated
void Steam_Overlay::overlay_state_hook(bool ready)
{
    PRINT_DEBUG("%i", (int)ready);

    // NOTE usage of local objects here cause an exception when this is called with false state
    // the reason is that by the time this hook is called, the object may have been already destructed
    // this is why we use global mutex
    // TODO this also doesn't seem right, no idea why it happens though
    // NOTE after initializing the renderer detector on another thread this was solved
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!setup_overlay_called) return;

    is_ready = ready;
    stats.reset_samples();

    if (ready) {
        // Device reset can invalidate GPU resources after the initial pass.
        last_loaded_ach_icon = 0;
        next_icon_attempt = {};
        // Antichamber may crash here because ImGui Context is null!, no idea why
        bool not_yet = false;
        if (ImGui::GetCurrentContext() && late_init_imgui.compare_exchange_weak(not_yet, true)) {
            PRINT_DEBUG("late init ImGui");

            ImGuiIO &io = ImGui::GetIO();
            // disable loading the default ini file
            io.IniFilename = NULL;

            ImGuiStyle &style = ImGui::GetStyle();
            // Disable round window
            style.WindowRounding = 0.0;
        }
    }
}

// called when the user presses SHIFT + TAB
bool Steam_Overlay::open_overlay_hook(bool toggle)
{
    if (toggle) {
        ShowOverlay(!show_overlay);
    }

    return show_overlay;
}

// mirrors the false tokens accepted by simpleini's GetBoolValue(): "", "0", "f...", "n...", "off"
static bool controller_toggle_disabled_token(const std::string &value)
{
    if (value.empty()) return true;

    switch (value[0]) {
        case '0':
        case 'f': // "false"
        case 'n': // "no"
            return true;
        case 'o': // "off"
            return value == "off";
        default:
            return false;
    }
}

// translate the ini string into a controller button and arm the poller.
// a single setting doubles as the on/off switch, so an empty value, "0", "off",
// or "false" disables it (same as omitting the setting entirely). this mirrors
// parse_key_combo()/parse_screenshot_key_combo(): the ini is read as a plain
// string by the settings parser, and translated here.
void Steam_Overlay::parse_controller_toggle()
{
    const std::string value = common_helpers::to_lower(common_helpers::string_strip(settings->overlay_controller_toggle_button));

    bool enabled = true;
    ControllerToggle::Button button = ControllerToggle::Button::Guide;

    if (controller_toggle_disabled_token(value)) {
        enabled = false;
    } else if (value == "start") {
        button = ControllerToggle::Button::Start;
    } else if (value == "back") {
        button = ControllerToggle::Button::Back;
    } else if (value != "guide") {
        PRINT_DEBUG("[X] Unknown controller_toggle_button value '%s', using 'guide'", value.c_str());
    }

    controller_toggle.Configure(enabled, button);
    if (enabled && !controller_toggle.Enabled()) {
        PRINT_DEBUG("Controller toggle unavailable for button '%s'", value.c_str());
    }
}

// only respond while the game window is focused, otherwise a controller press
// in another application would toggle our overlay
void Steam_Overlay::poll_controller_toggle()
{
    if (!controller_toggle.Enabled()) return;
#ifdef __WINDOWS__
    const HWND fg = GetForegroundWindow();
    DWORD fg_pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &fg_pid);
    if (!fg || fg_pid != GetCurrentProcessId()) {
        controller_toggle.Reset();
        return;
    }
#endif

    if (controller_toggle.Poll()) {
        PRINT_DEBUG("Controller hotkey triggered: toggling overlay");
        open_overlay_hook(true);
    }
}

void Steam_Overlay::allow_renderer_frame_processing(bool state, bool cleaning_up_overlay)
{
    // this is very important internally it calls the necessary fuctions
    // to properly update ImGui window size on the next overlay_render_proc() call

    if (state) {
        auto new_val = ++renderer_frame_processing_requests;
        if (new_val == 1) { // only take an action on first request
            // allow internal frmae processing
            _renderer->HideOverlayInputs(false);
            PRINT_DEBUG("enabled frame processing (count=%u)", new_val);
        }
    } else {
        if (renderer_frame_processing_requests > 0) {
            auto new_val = --renderer_frame_processing_requests;
            if (!new_val || cleaning_up_overlay) { // only take an action when the requests reach 0 or by force
                _renderer->HideOverlayInputs(true);
                PRINT_DEBUG("disabled frame processing (count=%u, force=%i)", new_val, (int)cleaning_up_overlay);
            }
        }
    }
}

void Steam_Overlay::obscure_game_input(bool state) {
    if (state) {
        auto new_val = ++obscure_cursor_requests;
        if (new_val == 1) { // only take an action on first request
            ImGuiIO &io = ImGui::GetIO();
            // force draw the cursor, otherwise games like Truberbrook will not have an overlay cursor
            io.MouseDrawCursor = state;
            // not necessary, just to be sure
            io.WantCaptureMouse = state;
            // not necessary, just to be sure
            io.WantCaptureKeyboard = state;

            // clip the cursor
            _renderer->HideAppInputs(true);
            PRINT_DEBUG("obscured app input (count=%u)", new_val);
        }
    } else {
        if (obscure_cursor_requests > 0) {
            auto new_val = --obscure_cursor_requests;
            if (!new_val) { // only take an action when the requests reach 0
                ImGuiIO &io = ImGui::GetIO();
                // force draw the cursor, otherwise games like Truberbrook will not have an overlay cursor
                io.MouseDrawCursor = state;
                // not necessary, just to be sure
                io.WantCaptureMouse = state;
                // not necessary, just to be sure
                io.WantCaptureKeyboard = state;

                // restore the old cursor
                _renderer->HideAppInputs(false);
                PRINT_DEBUG("restored app input (count=%u)", new_val);
            }
        }
    }
}

void Steam_Overlay::notify_sound_user_invite(friend_window_state& friend_state)
{
    if (settings->disable_overlay_friend_notification) return;

    if (!(friend_state.window_state & window_state_show)) {
        friend_state.window_state |= window_state_need_attention;
#ifdef __WINDOWS__
        auto wav_data = wav_files.find("overlay_friend_notification.wav");
        if (wav_files.end() != wav_data && wav_data->second.size()) {
            PlaySoundA((LPCSTR)&wav_data->second[0], NULL, SND_ASYNC | SND_MEMORY);
        } else {
            PlaySoundA((LPCSTR)notif_invite_wav, NULL, SND_ASYNC | SND_MEMORY);
        }
#endif
    }
}

void Steam_Overlay::notify_sound_user_achievement()
{
    if (settings->disable_overlay_achievement_notification) return;

#ifdef __WINDOWS__
    auto wav_data = wav_files.find("overlay_achievement_notification.wav");
    if (wav_files.end() != wav_data && wav_data->second.size()) {
        PlaySoundA((LPCSTR)&wav_data->second[0], NULL, SND_ASYNC | SND_MEMORY);
    }
#endif
}

void Steam_Overlay::notify_sound_auto_accept_friend_invite()
{
#ifdef __WINDOWS__
    auto wav_data = wav_files.find("overlay_friend_notification.wav");
    if (wav_files.end() != wav_data && wav_data->second.size()) {
        PlaySoundA((LPCSTR)&wav_data->second[0], NULL, SND_ASYNC | SND_MEMORY);
    } else {
        PlaySoundA((LPCSTR)notif_invite_wav, NULL, SND_ASYNC | SND_MEMORY);
    }
#endif
}

int find_free_id(std::vector<int> &ids, int base)
{
    std::sort(ids.begin(), ids.end());

    int id = base;
    for (auto i : ids)
    {
        if (id < i)
            break;
        id = i + 1;
    }

    return id > (base+max_window_id) ? 0 : id;
}

int find_free_friend_id(const std::map<Friend, friend_window_state, Friend_Less> &friend_windows)
{
    std::vector<int> ids{};
    ids.reserve(friend_windows.size());

    std::for_each(friend_windows.begin(), friend_windows.end(), [&ids](std::pair<Friend const, friend_window_state> const& i)
    {
        ids.emplace_back(i.second.id);
    });

    return find_free_id(ids, base_friend_window_id);
}

int find_free_notification_id(std::vector<Notification> const& notifications)
{
    std::vector<int> ids{};
    ids.reserve(notifications.size());

    std::for_each(notifications.begin(), notifications.end(), [&ids](Notification const& i)
    {
        ids.emplace_back(i.id);
    });


    // Zero is the failure sentinel.
    return find_free_id(ids, base_notif_window_id + 1);
}

bool Steam_Overlay::submit_notification(
    notification_type type,
    const std::string &msg,
    std::pair<const Friend, friend_window_state> *frd,
    Overlay_Achievement *ach)
{
    PRINT_DEBUG("%i", (int)type);
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return false;

    int id = find_free_notification_id(notifications);
    if (id == 0) {
        PRINT_DEBUG("error no free id to create a notification window");
        return false;
    }

    Notification notif{};
    notif.started = std::chrono::steady_clock::now();
    notif.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch());
    notif.id = id;
    notif.type = (uint8)type;
    notif.message = msg;
    notif.frd = frd;
    if (ach) notif.ach = *ach;

    notifications.emplace_back(notif);
    allow_renderer_frame_processing(true);
    // uncomment this block to obscure cursor input and steal focus for these specific notifications
    switch (type) {
        // we want to steal focus for these ones
        case notification_type::invite:
            obscure_game_input(true);
        break;

        // not effective
        case notification_type::achievement_progress:
        case notification_type::achievement:
        case notification_type::auto_accept_invite:
        case notification_type::message:
        case notification_type::game_update:
        case notification_type::screenshot:
            // nothing
        break;

        default:
            PRINT_DEBUG("error unhandled type %i", (int)type);
        break;
    }

    return true;
}

void Steam_Overlay::add_chat_message_notification(std::string const &message)
{
    if (settings->disable_overlay_friend_notification) return;

    PRINT_DEBUG("'%s'", message.c_str());
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

    submit_notification(notification_type::message, message);
}

void Steam_Overlay::show_test_achievement()
{
    PRINT_DEBUG_ENTRY();
    Overlay_Achievement ach{};
    ach.preview = true;
    ach.title = translationTestAchievement[current_language];
    ach.description = "~~~ " + ach.title + " ~~~";
    // Inclusive draw: 0 = progress, 1-3 = common, 4-6 = epic, 7-9 = legendary.
    const auto sample = common_helpers::rand_number(9);
    const bool for_progress = sample == 0;
    ach.achieved = !for_progress;
    if (for_progress) {
        ach.max_progress = 100;
        ach.progress = static_cast<uint32>(50 + common_helpers::rand_number(50));
    } else {
        ach.unlock_percentage = sample >= 7 ? 0.5f : sample >= 4 ? 5.0f : 50.0f;
    }

    if (!achievements.empty()) {
        auto &source = achievements[common_helpers::rand_number(achievements.size() - 1)];
        try_load_ach_icon(source, ach.achieved, settings->paginated_achievements_icons == 0);
        ach.icon = source.icon;
        ach.icon_gray = source.icon_gray;
        ach.name = source.name;
        ach.icon_handle = source.icon_handle;
        ach.icon_gray_handle = source.icon_gray_handle;
    }

    post_achievement_notification(ach, for_progress);
}

void Steam_Overlay::build_friend_context_menu(Friend const& frd, friend_window_state& state)
{
    if (ImGui::BeginPopupContextItem("Friends_ContextMenu", 1)) {
        // this is set to true if any button was clicked
        // otherwise, after clicking any button, the menu will be persistent
        bool close_popup = false;

        // user clicked on "chat"
        if (ImGui::Button(translationChat[current_language])) {
            close_popup = true;
            state.window_state |= window_state_show;
        }
        // user clicked on "copy id" on a friend
        if (ImGui::Button(translationCopyId[current_language])) {
            close_popup = true;
            auto friend_id_str = std::to_string(frd.id());
            ImGui::SetClipboardText(friend_id_str.c_str());
        }
        // If we have the same appid, activate the invite/join buttons
        if (settings->get_local_game_id().AppID() == frd.appid()) {
            // user clicked on "invite to game"
            std::string translationInvite_tmp(translationInvite[current_language]);
            translationInvite_tmp.append("##PopupInviteToGame");
            if (i_have_lobby && ImGui::Button(translationInvite_tmp.c_str())) {
                close_popup = true;
                state.window_state |= window_state_invite;
                has_friend_action.push(frd);
            }

            // user clicked on "accept game invite"
            std::string translationJoin_tmp(translationJoin[current_language]);
            translationJoin_tmp.append("##PopupAcceptInvite");
            if (state.joinable && ImGui::Button(translationJoin_tmp.c_str())) {
                close_popup = true;
                // don't bother adding this friend if the button "invite all" was clicked
                // we will send them the invitation later in Steam_Overlay::steam_run_callback()
                if (!invite_all_friends_clicked) {
                    state.window_state |= window_state_join;
                    has_friend_action.push(frd);
                }
            }
        }

        if (close_popup || invite_all_friends_clicked) {
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

void Steam_Overlay::build_friend_window(Friend const& frd, friend_window_state& state)
{
    if (!(state.window_state & window_state_show))
        return;

    bool show = true;
    bool send_chat_msg = false;

    float width = ImGui::CalcTextSize("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA").x;

    if (state.window_state & window_state_need_attention && ImGui::IsWindowFocused()) {
        state.window_state &= ~window_state_need_attention;
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2{ width, ImGui::GetFontSize()*8 + ImGui::GetFrameHeightWithSpacing()*4 },
        ImVec2{ std::numeric_limits<float>::max() , std::numeric_limits<float>::max() });

    ImGui::SetNextWindowBgAlpha(1.0f);
    // Window id is after the ###, the window title is the friend name
    std::string friend_window_id = std::move("###" + std::to_string(state.id));
    if (ImGui::Begin((state.window_title + friend_window_id).c_str(), &show)) {
        if (state.window_state & window_state_need_attention && ImGui::IsWindowFocused()) {
            state.window_state &= ~window_state_need_attention;
        }

        // Fill this with the chat box and maybe the invitation
        if (state.window_state & (window_state_lobby_invite | window_state_rich_invite)) {
            ImGui::LabelText("##label", translationInvitedYouToJoinTheGame[current_language], frd.name().c_str(), frd.appid());
            ImGui::SameLine();
            if (ImGui::Button(translationAccept[current_language])) {
                state.window_state |= window_state_join;
                this->has_friend_action.push(frd);
            }

            ImGui::SameLine();
            if (ImGui::Button(translationRefuse[current_language])) {
                state.window_state &= ~(window_state_lobby_invite | window_state_rich_invite);
            }
        }

        ImGui::InputTextMultiline("##chat_history", &state.chat_history[0], state.chat_history.length(), { -1.0f, -2.0f * ImGui::GetFontSize() }, ImGuiInputTextFlags_ReadOnly);
        // TODO: Fix the layout of the chat line + send button.
        // It should be like this: chat input should fill the window size minus send button size (button size is fixed)
        // |------------------------------|
        // | /--------------------------\ |
        // | |                          | |
        // | |       chat history       | |
        // | |                          | |
        // | \--------------------------/ |
        // | [____chat line______] [send] |
        // |------------------------------|
        //
        // And it is like this
        // |------------------------------|
        // | /--------------------------\ |
        // | |                          | |
        // | |       chat history       | |
        // | |                          | |
        // | \--------------------------/ |
        // | [__chat line__] [send]       |
        // |------------------------------|
        float wnd_width = ImGui::GetContentRegionAvail().x;
        ImGuiStyle &style = ImGui::GetStyle();
        wnd_width -= ImGui::CalcTextSize(translationSend[current_language]).x + style.FramePadding.x * 2 + style.ItemSpacing.x + 1;

        uint64_t frd_id = frd.id();
        ImGui::PushID((const char *)&frd_id, (const char *)&frd_id + sizeof(frd_id));
        ImGui::PushItemWidth(wnd_width);

        if (ImGui::InputText("##chat_line", state.chat_input, max_chat_len, ImGuiInputTextFlags_EnterReturnsTrue)) {
            send_chat_msg = true;
            ImGui::SetKeyboardFocusHere(-1);
        }

        ImGui::PopItemWidth();
        ImGui::PopID();

        ImGui::SameLine();

        if (ImGui::Button(translationSend[current_language])) {
            send_chat_msg = true;
        }

        if (send_chat_msg) {
            if (!(state.window_state & window_state_send_message)) {
                has_friend_action.push(frd);
                state.window_state |= window_state_send_message;
            }
        }
    }

    // User closed the friend window
    if (!show) {
        state.window_state &= ~window_state_show;
    }

    ImGui::End();
}


std::chrono::milliseconds Steam_Overlay::get_notification_duration(notification_type type)
{
    switch (type)
    {
    case notification_type::message:
        return std::chrono::milliseconds(settings->overlay_appearance.notification_duration_chat);

    case notification_type::invite:
        return std::chrono::milliseconds(settings->overlay_appearance.notification_duration_invitation);

    case notification_type::achievement:
        return std::chrono::milliseconds(settings->overlay_appearance.notification_duration_achievement);

    case notification_type::achievement_progress:
        return std::chrono::milliseconds(settings->overlay_appearance.notification_duration_progress);

    case notification_type::auto_accept_invite:
        return Notification::default_show_time;

    case notification_type::game_update:
        return std::chrono::hours(24); // stay until user clicks a button

    case notification_type::screenshot:
        return std::chrono::milliseconds(settings->overlay_appearance.notification_duration_screenshot);
    }

    PRINT_DEBUG("ERROR unhandled type %i", (int)type);
    return Notification::default_show_time;
}

// set the position of the next notification
void Steam_Overlay::set_next_notification_pos(std::pair<float, float> scrn_size, std::chrono::milliseconds elapsed, std::chrono::milliseconds duration, Notification &noti, struct NotificationsCoords &coords)
{
    const float scrn_width = scrn_size.first;
    const float scrn_height = scrn_size.second;

    const float noti_width = scrn_width * Notification::width_percent;
    const auto type = static_cast<notification_type>(noti.type);
    const auto &style = settings->overlay_appearance;
    auto pos = Overlay_Appearance::default_pos;
    switch (type) {
        case notification_type::achievement_progress:
        case notification_type::achievement: pos = style.ach_earned_pos; break;
        case notification_type::invite: pos = style.invite_pos; break;
        case notification_type::message: pos = style.chat_msg_pos; break;
        case notification_type::game_update: pos = style.game_update_pos; break;
        default: break;
    }

    // Notification content is immutable. Reflow on resize or font scale changes.
    if (noti.measured_height <= 0 || noti.measured_width != noti_width ||
        noti.measured_font_size != ImGui::GetFontSize()) {
        const auto &global_style = ImGui::GetStyle();
        const float padding_all_sides = 2 * (global_style.WindowPadding.y + global_style.WindowPadding.x);
        const float text_width = noti_width - padding_all_sides - global_style.ItemSpacing.x;
        float noti_height = 0.0f;
        if (type == notification_type::achievement || type == notification_type::achievement_progress) {
            const auto &ach = noti.ach.value();
            const float ach_text_width = text_width - style.icon_size;
            ImGui::PushFont(font_ach_title);
            float new_msg_height = ImGui::CalcTextSize(
                ach.title.c_str(),
                ach.title.c_str() + ach.title.size(),
                false,
                ach_text_width
            ).y;
            ImGui::PopFont();
            if (ach.description.size()) {
                ImGui::PushFont(font_ach_desc);
                new_msg_height += global_style.ItemSpacing.y + ImGui::CalcTextSize(
                    ach.description.c_str(),
                    ach.description.c_str() + ach.description.size(),
                    false,
                    ach_text_width
                ).y;
                ImGui::PopFont();
            }
            const float biggest_noti_height = (std::max)(style.icon_size, new_msg_height);

            // Account for table cell padding: the row needs (icon/text height) + 2*CP,
            // but the window border clips the bottom CP.  3*CP covers both cell
            // padding directions AND the border inset so the spacing is symmetric.
            noti_height = biggest_noti_height + 3.0f * global_style.CellPadding.y;

            if (type == notification_type::achievement_progress && !ach.achieved && ach.max_progress > 0)
                noti_height += style.font_size + global_style.WindowPadding.y;
        } else if (type == notification_type::game_update) {
            // The popup renders: title, spacing, version, date, spacing, button row
            // (no message text, no separator, no "Installed build" lines)
            // Use GetFrameHeight() for the button row (taller than font_size due to FramePadding)
            float text_lines = 1.0f;  // title only
            if (settings->pending_update_version.size()) text_lines += 1.0f;
            if (settings->pending_update_date.size()) text_lines += 1.0f;
            noti_height = (text_lines * style.font_size)
                + ImGui::GetFrameHeight()
                + (5.0f * global_style.ItemSpacing.y);
        } else {
            noti_height = ImGui::CalcTextSize(noti.message.c_str(), nullptr, false, text_width).y;
            if (type == notification_type::invite)
                noti_height += style.font_size + global_style.WindowPadding.y;
        }
        noti.measured_height = noti_height + 2 * global_style.WindowPadding.y;
        noti.measured_width = noti_width;
        noti.measured_font_size = ImGui::GetFontSize();
    }
    const float noti_height = noti.measured_height;
    // Keep per-category positions until the game explicitly selects a corner.
    using Position = Overlay_Appearance::NotificationPosition;
    switch (notif_position) {
        case k_EPositionTopLeft: pos = Position::top_left; break;
        case k_EPositionTopRight: pos = Position::top_right; break;
        case k_EPositionBottomLeft: pos = Position::bot_left; break;
        case k_EPositionBottomRight: pos = Position::bot_right; break;
        default: break;
    }

    // 0 on the y-axis is top, 0 on the x-axis is left
    float x = 0.0f;
    float y = 0.0f;
    float animate_size = 0.0f;
    const float margin_y = settings->overlay_appearance.notification_margin_y;
    const float margin_x = settings->overlay_appearance.notification_margin_x + h_inset;

    switch (pos) {
    // top
    case Overlay_Appearance::NotificationPosition::top_left:
        animate_size = animate_factor(elapsed, duration) * noti_width;
        x = margin_x - animate_size;
        y = coords.top_left.second + margin_y;
        coords.top_left.second = y + noti_height;
    break;
    case Overlay_Appearance::NotificationPosition::top_center:
        animate_size = animate_factor(elapsed, duration) * noti_height;
        x = (scrn_width / 2) - (noti_width / 2);
        y = coords.top_center.second + margin_y - animate_size;
        coords.top_center.second = y + noti_height;
    break;
    case Overlay_Appearance::NotificationPosition::top_right:
        animate_size = animate_factor(elapsed, duration) * noti_width;
        x = (scrn_width - noti_width - margin_x) + animate_size;
        y = coords.top_right.second + margin_y;
        coords.top_right.second = y + noti_height;
    break;

    // bot
    case Overlay_Appearance::NotificationPosition::bot_left:
        animate_size = animate_factor(elapsed, duration) * noti_width;
        x = margin_x - animate_size;
        y = scrn_height - coords.bot_left.second - margin_y - noti_height;
        coords.bot_left.second = scrn_height - y;
    break;
    case Overlay_Appearance::NotificationPosition::bot_center:
        animate_size = animate_factor(elapsed, duration) * noti_height;
        x = (scrn_width / 2) - (noti_width / 2);
        y = scrn_height - coords.bot_center.second - margin_y - noti_height + animate_size;
        coords.bot_center.second = scrn_height - y;
    break;
    case Overlay_Appearance::NotificationPosition::bot_right:
        animate_size = animate_factor(elapsed, duration) * noti_width;
        x = (scrn_width - noti_width - margin_x) + animate_size;
        y = scrn_height - coords.bot_right.second - margin_y - noti_height;
        coords.bot_right.second = scrn_height - y;
    break;

    default: /* satisfy compiler warning */ break;
    }

    ImGui::SetNextWindowPos(ImVec2( x, y ));
    ImGui::SetNextWindowSize(ImVec2(noti_width, noti_height));
}

float Steam_Overlay::animate_factor(std::chrono::milliseconds elapsed, std::chrono::milliseconds duration)
{
    if (settings->overlay_appearance.notification_animation <= 0) return 0.0f; // no animation

    std::chrono::milliseconds animation_duration(settings->overlay_appearance.notification_animation);
    // PRINT_DEBUG("ELAPSED %u/%u/%u", (uint32)elapsed.count(), (uint32)duration.count(), (uint32)animation_duration.count());

    float factor = 0.0f;
    if (elapsed < animation_duration) { // sliding in
        factor = 1.0f - (static_cast<float>(elapsed.count()) / animation_duration.count());
        // PRINT_DEBUG("SHOW FACTOR %f", factor);
    } else {
        // time between sliding in/out animation
        // here we add the animation duration because we want to count after the animation
        // if we have 1 sec animation & 2 sec show time:
        //   the duration will start at < 1 sec during the initial animation
        //   after the animation (1 sec), the duration will be >= 1 sec
        //   but since we want 2 sec show time, the duration must last 3 sec
        auto steady_time = animation_duration + duration;
        if (elapsed > steady_time) {
            factor = static_cast<float>((elapsed - steady_time).count()) / animation_duration.count();
            // PRINT_DEBUG("HIDE FACTOR %f", factor);
        }
    }

    return factor;
}

void Steam_Overlay::add_ach_progressbar(const Overlay_Achievement &ach)
{
    if (!ach.achieved && ach.max_progress > 0) {
        char buf[32]{};
        sprintf(buf, "%u/%u", ach.progress, ach.max_progress);
        ImGui::ProgressBar((float)ach.progress / ach.max_progress, { -1 , settings->overlay_appearance.font_size }, buf);
    }
}

ImVec4 Steam_Overlay::get_notification_bg_rgba_safe()
{
    if (settings->overlay_appearance.notification_r >= 0 &&
        settings->overlay_appearance.notification_g >= 0 &&
        settings->overlay_appearance.notification_b >= 0 &&
        settings->overlay_appearance.notification_a >= 0)
    {
        return ImVec4(
            settings->overlay_appearance.notification_r,
            settings->overlay_appearance.notification_g,
            settings->overlay_appearance.notification_b,
            settings->overlay_appearance.notification_a
        );
    }

    // fallback to dark-gray background
    return ImVec4(
        0.12f,
        0.14f,
        0.21f,
        1.0f
    );
}

// Overstrike using the same wrap width without creating a second layout item.
static void draw_achievement_title(const char *text, bool bold, bool wrap)
{
    const float width = wrap ? ImGui::GetContentRegionAvail().x : 0.0f;
    if (wrap) ImGui::TextWrapped("%s", text);
    else ImGui::TextUnformatted(text);
    if (bold && ImGui::IsItemVisible()) {
        auto pos = ImGui::GetItemRectMin();
        pos.x += 1.0f;
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), pos,
            ImGui::GetColorU32(ImGuiCol_Text), text, nullptr, width);
    }
}

using achievement_effect::Rarity;

static ImU32 achievement_edge(Rarity tier, int alpha)
{
    return tier == Rarity::legendary ? IM_COL32(255, 100, 124, alpha) : IM_COL32(255, 215, 90, alpha);
}

static ImU32 achievement_glow(Rarity tier, int alpha)
{
    return tier == Rarity::legendary ? IM_COL32(222, 54, 91, alpha) : IM_COL32(218, 165, 32, alpha);
}

// Render the diagonal as six gradient strips. Keep the text above the sweep.
static void draw_pearl_band(ImDrawList *dl, achievement_effect::Sweep sweep, float opacity)
{
    if (sweep.strength <= 0 || opacity <= 0) return;
    const auto pos = ImGui::GetWindowPos();
    const auto size = ImGui::GetWindowSize();
    const auto uv = ImGui::GetFontTexUvWhitePixel();
    const auto &stops = achievement_effect::pearl;
    const float top = pos.x + size.x * sweep.at(0);
    const float shift = size.x * sweep.slant;
    const float radius = size.x * sweep.radius;
    auto vertex = [&](const achievement_effect::Stop &stop, bool lower) {
        const float x = top + radius * stop.x + (lower ? shift : 0);
        const int alpha = int(stop.alpha * opacity * sweep.strength);
        dl->PrimVtx({x, pos.y + (lower ? size.y : 0)}, uv, IM_COL32(stop.r, stop.g, stop.b, alpha));
    };
    const int count = 6 * (int(stops.size()) - 1);
    dl->PrimReserve(count, count);
    for (size_t i = 1; i < stops.size(); ++i) {
        vertex(stops[i-1], false); vertex(stops[i], false); vertex(stops[i], true);
        vertex(stops[i-1], false); vertex(stops[i], true); vertex(stops[i-1], true);
    }
}

static void draw_pearl_edges(ImDrawList *dl, achievement_effect::Sweep sweep, float opacity, float rounding)
{
    if (sweep.strength <= 0 || opacity <= 0) return;
    const auto pos = ImGui::GetWindowPos();
    const auto size = ImGui::GetWindowSize();
    const float inset = 2.0f + (std::max)(0.0f, rounding);
    if (size.x <= 2 * inset) return;
    const auto &stops = achievement_effect::reflection;
    auto color = [&](const achievement_effect::Stop &s) {
        return IM_COL32(s.r, s.g, s.b, int(s.alpha * opacity * sweep.strength));
    };
    dl->PushClipRect({pos.x + inset, pos.y}, {pos.x + size.x - inset, pos.y + size.y}, true);
    for (const float y : {2.5f, size.y - 2.5f}) {
        const float center = pos.x + size.x * sweep.at(y / size.y);
        const float radius = size.x * sweep.radius;
        for (size_t i = 1; i < stops.size(); ++i) {
            const auto left = color(stops[i-1]), right = color(stops[i]);
            dl->AddRectFilledMultiColor({center + radius * stops[i-1].x, pos.y + y - 1},
                {center + radius * stops[i].x, pos.y + y + 1}, left, right, right, left);
        }
    }
    dl->PopClipRect();
}

void Steam_Overlay::build_notifications(float width, float height)
{
    const auto now = std::chrono::steady_clock::now();
    std::queue<Friend> friend_actions_temp{};

    ImGui::PushFont(font_notif);
    // Add window rounding
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, settings->overlay_appearance.notification_rounding);

    NotificationsCoords coords{};
    // Only the first window in each stack needs the extra vertical inset.
    coords.top_left.second = coords.top_center.second = coords.top_right.second = static_cast<float>(v_inset);
    coords.bot_left.second = coords.bot_center.second = coords.bot_right.second = static_cast<float>(v_inset);
    for (auto it = notifications.begin(); it != notifications.end(); ++it) {
        auto noti_duration = get_notification_duration((notification_type)it->type);
        if (noti_duration.count() <= 0) {
            it->expired = true;
            continue;
        }

        // *2 for sliding in & out animation
        auto total_allowed_duration = noti_duration + std::chrono::milliseconds(settings->overlay_appearance.notification_animation * 2);
        const auto elapsed_notif = std::chrono::duration_cast<std::chrono::milliseconds>(now - it->started);
        if (elapsed_notif > total_allowed_duration) {
            it->expired = true;
            continue;
        }

        float settings_noti_alpha = settings->overlay_appearance.notification_a >= 0.0f && settings->overlay_appearance.notification_a <= 1.0f
            ? settings->overlay_appearance.notification_a
            : 1.0f;

        const bool is_achievement = (notification_type)it->type == notification_type::achievement;
        const auto tier = achievement_effect::rarity(is_achievement, it->ach ? it->ach->unlock_percentage : -1.0f);
        const bool accented = tier != Rarity::common;
        ImVec4 border(0, 0, 0, settings_noti_alpha);
        if (tier == Rarity::epic) border = ImVec4(32 / 255.f, 24 / 255.f, 8 / 255.f, settings_noti_alpha);
        if (tier == Rarity::legendary) border = ImVec4(42 / 255.f, 12 / 255.f, 23 / 255.f, settings_noti_alpha);
        ImGui::PushStyleColor(ImGuiCol_Border, border);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, get_notification_bg_rgba_safe());
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(255, 255, 255, settings_noti_alpha * 2));
        if (accented) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);
        }

        // some extra window flags for each notification type
        ImGuiWindowFlags extra_flags = ImGuiWindowFlags_NoFocusOnAppearing;
        switch ((notification_type)it->type) {
            // games like "Mafia Definitive Edition" will pause the entire game/scene if focus was stolen
            // be less intrusive for notifications that do not require interaction
            case notification_type::achievement_progress:
            case notification_type::achievement:
            case notification_type::auto_accept_invite:
            case notification_type::message:
                extra_flags |= ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoInputs;
            break;

            case notification_type::invite:
            case notification_type::game_update:
            case notification_type::screenshot:
                // nothing (needs input for buttons)
            break;

            default:
                PRINT_DEBUG("error unhandled flags for type %i", (int)it->type);
            break;
        }

        std::string wnd_name = "NotiPopupShow" + std::to_string(it->id);

        set_next_notification_pos({width, height}, elapsed_notif, noti_duration, *it, coords);
        if (ImGui::Begin(wnd_name.c_str(), nullptr,
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize | extra_flags)) {
            achievement_effect::Sweep sweep{};
            const auto slide_ms = settings->overlay_appearance.notification_animation;
            if (tier == Rarity::legendary && slide_ms > 0) {
                sweep = achievement_effect::legendary_sweep(int(elapsed_notif.count() - slide_ms), int(noti_duration.count()));
                draw_pearl_band(ImGui::GetWindowDrawList(), sweep, settings_noti_alpha);
            }
            switch ((notification_type)it->type) {
                case notification_type::achievement_progress:
                case notification_type::achievement: {
                    const auto &ach = it->ach.value();
                    auto &icon_rsrc = (notification_type)it->type == notification_type::achievement
                        ? ach.icon
                        : ach.icon_gray;
                    if (icon_rsrc && icon_rsrc->GetResourceId() != 0 && ImGui::BeginTable("imgui_table", 2)) {
                        ImGui::TableSetupColumn("imgui_table_image", ImGuiTableColumnFlags_WidthFixed, settings->overlay_appearance.icon_size);
                        ImGui::TableSetupColumn("imgui_table_text");
                        ImGui::TableNextRow(ImGuiTableRowFlags_None, settings->overlay_appearance.icon_size);

                        ImGui::TableSetColumnIndex(0);
                        ImGui::Image(icon_rsrc->GetResourceId(), ImVec2(settings->overlay_appearance.icon_size, settings->overlay_appearance.icon_size));
                        if (sweep.strength > 0) {
                            auto *dl = ImGui::GetWindowDrawList();
                            dl->PushClipRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), true);
                            draw_pearl_band(dl, sweep, settings_noti_alpha);
                            dl->PopClipRect();
                        }
                        ImGui::TableSetColumnIndex(1);
                        ImGui::PushFont(font_ach_title);
                        draw_achievement_title(ach.title.c_str(), settings->overlay_appearance.font_ach_title_bold, true);
                        ImGui::PopFont();
                        if (ach.description.size()) {
                            ImGui::PushFont(font_ach_desc);
                            ImGui::TextWrapped("%s", ach.description.c_str());
                            ImGui::PopFont();
                        }

                        ImGui::EndTable();
                    } else {
                        ImGui::PushFont(font_ach_title);
                        draw_achievement_title(ach.title.c_str(), settings->overlay_appearance.font_ach_title_bold, true);
                        ImGui::PopFont();
                        if (ach.description.size()) {
                            ImGui::PushFont(font_ach_desc);
                            ImGui::TextWrapped("%s", ach.description.c_str());
                            ImGui::PopFont();
                        }
                    }

                    if ((notification_type)it->type == notification_type::achievement_progress) {
                        add_ach_progressbar(ach);
                    }
                }
                break;

                case notification_type::invite: {
                    ImGui::TextWrapped("%s", it->message.c_str());
                    if (ImGui::Button(translationJoin[current_language])) {
                        it->frd->second.window_state |= window_state_join;
                        friend_actions_temp.push(it->frd->first);
                        it->expired = true;
                    }
                }
                break;

                case notification_type::message:
                    ImGui::TextWrapped("%s", it->message.c_str());
                break;

                case notification_type::auto_accept_invite:
                case notification_type::screenshot:
                    ImGui::TextWrapped("%s", it->message.c_str());
                break;

                case notification_type::game_update: {
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 2));
                    ImGui::TextWrapped("Game update available!");
                    ImGui::Spacing();

                    // Show version string with "SteamDB Build " removed for compactness
                    if (settings->pending_update_version.size()) {
                        std::string clean = settings->pending_update_version;
                        static const std::string steamdb_label = "(SteamDB Build ";
                        auto pos = clean.find(steamdb_label);
                        if (pos != std::string::npos) {
                            auto build_start = pos + steamdb_label.size();
                            auto build_end = clean.find(")", build_start);
                            if (build_end != std::string::npos) {
                                clean = clean.substr(0, pos) + "("
                                    + clean.substr(build_start, build_end - build_start) + ")";
                            }
                        }
                        ImGui::TextWrapped("%s", clean.c_str());
                    }

                    // Show date formatted to local time (RSS date is always UTC +0000)
                    // RSS format: "Thu, 04 Jun 2026 05:22:08 +0000"
                    if (settings->pending_update_date.size() && settings->pending_update_date.size() >= 25) {
                        const std::string &date = settings->pending_update_date;
                        int day = std::stoi(date.substr(5, 2));
                        std::string mon = date.substr(8, 3);
                        int year = std::stoi(date.substr(12, 4));
                        int hour = std::stoi(date.substr(17, 2));
                        int min  = std::stoi(date.substr(20, 2));

                        static const char *months[] = {
                            "Jan","Feb","Mar","Apr","May","Jun",
                            "Jul","Aug","Sep","Oct","Nov","Dec"
                        };
                        int month = -1;
                        for (int i = 0; i < 12; ++i) {
                            if (mon == months[i]) { month = i; break; }
                        }

                        if (month >= 0) {
                            std::tm tm = {};
                            tm.tm_year = year - 1900;
                            tm.tm_mon  = month;
                            tm.tm_mday = day;
                            tm.tm_hour = hour;
                            tm.tm_min  = min;
                            tm.tm_sec  = 0;
                            tm.tm_isdst = 0; // UTC, no DST

                            std::tm local_tm = {};
#ifdef _WIN32
                            time_t utc_time = _mkgmtime(&tm);
                            localtime_s(&local_tm, &utc_time);
#else
                            time_t utc_time = timegm(&tm);
                            localtime_r(&utc_time, &local_tm);
#endif

                            char buf[64];
                            std::strftime(buf, sizeof(buf), "%b %d, %Y %H:%M:%S", &local_tm);
                            ImGui::TextWrapped("%s", buf);
                        } else {
                            ImGui::TextWrapped("%s", date.c_str());
                        }
                    }

                    ImGui::Spacing();
                    if (ImGui::Button("Updated")) {
                        // Update the active branch's build_id in branches.json
                        for (auto &branch : settings->branches) {
                            if (branch.active) {
                                branch.build_id = settings->pending_update_latest_build;
                                branch.time_updated_epoch = (uint32)std::chrono::duration_cast<std::chrono::seconds>(
                                    std::chrono::system_clock::now().time_since_epoch()).count();
                                break;
                            }
                        }
                        save_branches_json(settings->branches, local_storage);
                        it->expired = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Get update")) {
                        std::string url = "https://cs.rin.ru/forum/search.php?keywords="
                            + std::to_string(settings->get_local_game_id().AppID())
                            + "&sf=msgonly&sr=topics";
#ifdef _WIN32
                        ShellExecuteA(NULL, "open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
#else
                        if (auto open = ImGui::GetPlatformIO().Platform_OpenInShellFn)
                            open(ImGui::GetCurrentContext(), url.c_str());
#endif
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("X")) {
                        it->expired = true;
                    }
                    ImGui::PopStyleVar();
                }
                break;

                default:
                    PRINT_DEBUG("error unhandled notification for type %i", (int)it->type);
                break;
            }

            if (is_achievement) {
                const ImVec2 wnd_pos = ImGui::GetWindowPos();
                const ImVec2 wnd_size = ImGui::GetWindowSize();
                if (accented) {
                    const float glow_alpha = tier == Rarity::legendary ? 180.0f + 65.0f * sweep.pulse : 180.0f;
                    const float inset = 2.0f;
                    const ImVec2 border_min(wnd_pos.x + inset, wnd_pos.y + inset);
                    const ImVec2 border_max(wnd_pos.x + wnd_size.x - inset, wnd_pos.y + wnd_size.y - inset);
                    const float rounding = settings->overlay_appearance.notification_rounding;
                    const int   steps = 4;
                    const float step_px = 1.8f;
                    const float max_expand = step_px * (float)steps;

                    // Include both the outer glow and the inner edge in the clip rect.
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    dl->PushClipRect(
                        ImVec2(wnd_pos.x - max_expand, wnd_pos.y - max_expand),
                        ImVec2(wnd_pos.x + wnd_size.x + max_expand,
                               wnd_pos.y + wnd_size.y + max_expand),
                        false);
                    for (int i = steps; i >= 1; --i) {
                        const float expand = step_px * (float)i;
                        const ImVec2 lo(border_min.x - expand, border_min.y - expand);
                        const ImVec2 hi(border_max.x + expand, border_max.y + expand);
                        const int a = (int)(glow_alpha * (1.0f - (float)(i - 1) / (float)steps) * settings_noti_alpha);
                        dl->AddRect(lo, hi, achievement_glow(tier, a), rounding + expand, 0, 2.0f);
                    }
                    dl->AddRect(border_min, border_max, achievement_edge(tier, (int)(220.0f * settings_noti_alpha)),
                                rounding, 0, 2.0f);
                    draw_pearl_edges(dl, sweep, settings_noti_alpha, rounding);
                    dl->PopClipRect();
                } else {
                    const float inset = 1.0f;
                    const ImVec2 inner_min(wnd_pos.x + inset, wnd_pos.y + inset);
                    const ImVec2 inner_max(wnd_pos.x + wnd_size.x - inset, wnd_pos.y + wnd_size.y - inset);
                    const ImU32 accent_color = ImGui::ColorConvertFloat4ToU32(
                        ImVec4(1.0f, 1.0f, 1.0f, 0.82f * settings_noti_alpha));

                    ImGui::GetWindowDrawList()->AddRect(
                        inner_min,
                        inner_max,
                        accent_color,
                        settings->overlay_appearance.notification_rounding,
                        0,
                        2.0f);
                }
            }

            if (tier == Rarity::epic && slide_ms > 0) {
                const float shimmer_duration_ms = achievement_effect::sweep_ms;
                const float shimmer_delay_ms = achievement_effect::delay_ms;
                const float shimmer_elapsed_ms = static_cast<float>(
                    elapsed_notif.count() - settings->overlay_appearance.notification_animation) - shimmer_delay_ms;
                if (shimmer_elapsed_ms >= 0.0f && shimmer_elapsed_ms <= shimmer_duration_ms) {
                    float shimmer_t = shimmer_elapsed_ms / shimmer_duration_ms;
                    if (shimmer_t < 0.0f) shimmer_t = 0.0f;
                    if (shimmer_t > 1.0f) shimmer_t = 1.0f;

                    const ImVec2 wnd_pos = ImGui::GetWindowPos();
                    const ImVec2 wnd_size = ImGui::GetWindowSize();
                    const ImVec2 wnd_max(wnd_pos.x + wnd_size.x, wnd_pos.y + wnd_size.y);
                    const float sweep_width = wnd_size.x * 0.18f;
                    const float sweep_x = wnd_pos.x - sweep_width + (wnd_size.x + sweep_width * 2.0f) * shimmer_t;
                    const float alpha = (1.0f - shimmer_t) * 0.22f * settings_noti_alpha;

                    ImDrawList* draw_list = ImGui::GetWindowDrawList();
                    draw_list->PushClipRect(wnd_pos, wnd_max, true);
                    draw_list->AddQuadFilled(
                        ImVec2(sweep_x - sweep_width, wnd_pos.y),
                        ImVec2(sweep_x, wnd_pos.y),
                        ImVec2(sweep_x + sweep_width, wnd_max.y),
                        ImVec2(sweep_x, wnd_max.y),
                        ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 0.88f, 0.45f, alpha)));
                    draw_list->PopClipRect();
                }
            }

        }

        ImGui::End();

        if (accented) {
            ImGui::PopStyleVar();
        }
        ImGui::PopStyleColor(3);
    }

    ImGui::PopStyleVar();
    ImGui::PopFont();

    // erase all notifications whose visible time exceeded the max
    notifications.erase(std::remove_if(notifications.begin(), notifications.end(), [this](const Notification &item) {
        if (item.expired) {
            PRINT_DEBUG("removing a notification");
            allow_renderer_frame_processing(false);
            // uncomment this block to restore app input focus
            switch ((notification_type)item.type) {
                // we want to restore focus for these ones
                case notification_type::invite:
                    obscure_game_input(false);
                break;

                // not effective
                case notification_type::achievement_progress:
                case notification_type::achievement:
                case notification_type::auto_accept_invite:
                case notification_type::message:
                case notification_type::game_update:
                case notification_type::screenshot:
                    // nothing
                break;

                default:
                    PRINT_DEBUG("error unhandled remove for type %i", (int)item.type);
                break;
            }

            // Synthetic previews must never enter the history.
            if (!item.ach || !item.ach->preview) {
                NotificationHistoryEntry entry{};
                // Use actual achievement unlock time when available,
                // otherwise fall back to the notification display time.
                if (item.ach.has_value() && item.ach->unlock_time > 0) {
                    entry.timestamp = std::chrono::milliseconds(
                        static_cast<long long>(item.ach->unlock_time) * 1000);
                } else {
                    entry.timestamp = item.timestamp;
                }
                entry.type = item.type;
                entry.message = item.message;
                if (notification_history.size() >= MAX_NOTIFICATION_HISTORY) {
                    notification_history.pop_front();
                }
                notification_history.push_back(std::move(entry));
                notification_history_cache_dirty = true;
            }

            return true;
        }

        return false;
    }), notifications.end());

    if (!friend_actions_temp.empty()) {
        while (!friend_actions_temp.empty()) {
            has_friend_action.push(friend_actions_temp.front());
            friend_actions_temp.pop();
        }
    }
}

void Steam_Overlay::add_auto_accept_invite_notification()
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return;

    char tmp[TRANSLATION_BUFFER_SIZE]{};
    snprintf(tmp, sizeof(tmp), "%s", translationAutoAcceptFriendInvite[current_language]);

    submit_notification(notification_type::auto_accept_invite, tmp);
    notify_sound_auto_accept_friend_invite();
}

void Steam_Overlay::add_invite_notification(std::pair<const Friend, friend_window_state>& wnd_state)
{
    if (settings->disable_overlay_friend_notification) return;

    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return;

    char tmp[TRANSLATION_BUFFER_SIZE]{};
    auto &first_friend = wnd_state.first;
    auto &name = first_friend.name();
    snprintf(tmp, sizeof(tmp), translationInvitedYouToJoinTheGame[current_language], name.c_str(), (uint64)first_friend.appid());

    submit_notification(notification_type::invite, tmp, &wnd_state);
}

void Steam_Overlay::post_achievement_notification(Overlay_Achievement &ach, bool for_progress)
{
    if (settings->disable_overlay_achievement_notification) return;

    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    achievement_queue.push_back({ach, for_progress});
    if (ach.hidden && !ach.achieved) {
        auto &copy = achievement_queue.back().ach;
        copy.title = translationHiddenAchievement[current_language];
        copy.description.clear();
    }
}

static VRToastImageRequest vr_toast_style(const Overlay_Appearance &style)
{
    VRToastImageRequest request{};
    request.background[0] = style.notification_r;
    request.background[1] = style.notification_g;
    request.background[2] = style.notification_b;
    request.background[3] = style.notification_a;
    request.rounding = style.notification_rounding;
    request.animation_ms = style.notification_animation;
    using Position = Overlay_Appearance::NotificationPosition;
    switch (style.ach_earned_pos) {
        case Position::top_left:
        case Position::bot_left: request.slide_x = -1; break;
        case Position::top_center: request.slide_x = 0; request.slide_y = 1; break;
        case Position::bot_center: request.slide_x = 0; request.slide_y = -1; break;
        default: break;
    }
    return request;
}

VRToastImageRequest Steam_Overlay::prepare_vr_achievement(ScheduledAchievement &item)
{
    auto &ach = item.ach;
    auto request = vr_toast_style(settings->overlay_appearance);
    request.name = ach.name;
    request.title = ach.title;
    request.description = ach.description;
    request.progress = ach.progress;
    request.max_progress = ach.max_progress;
    request.achieved = ach.achieved;
    request.for_progress = item.for_progress;
    request.tier = achievement_effect::rarity(!item.for_progress && ach.achieved, ach.unlock_percentage);
    // Load the CPU image independently of desktop GPU pagination.
    if (!ach.name.empty() && settings->paginated_achievements_icons >= 0) {
        int &handle = ach.achieved ? ach.icon_handle : ach.icon_gray_handle;
        if (handle == Settings::UNLOADED_IMAGE_HANDLE) {
            handle = get_steam_client()->steam_user_stats->get_achievement_icon_handle(ach.name, ach.achieved, true);
        }
        const auto *img = settings->get_image(handle);
        if (img && img->width > 0 && img->width == img->height &&
            img->data.size() == size_t(img->width) * img->height * 4) {
            request.icon_rgba = img->data;
            request.icon_size = img->width;
        }
    }
    return request;
}

void Steam_Overlay::process_achievement_queue()
{
    // One schedule for both outputs. A failed native upload always keeps
    // desktop delivery, and the sound follows actual presentation.
    while (!achievement_queue.empty() && std::chrono::steady_clock::now() >= next_achievement) {
        auto &item = achievement_queue.front();
        if (!item.ach.preview && vr_bridge && vr_bridge->Busy()) break;
        bool delivered = false;
        if (!item.ach.preview && vr_bridge && vr_bridge->WantsToast()) {
            // Callbacks enter with global_mutex held. Avoid lock inversion
            // when requesting an icon from the render thread.
            std::unique_lock lock(global_mutex, std::try_to_lock);
            if (!lock) break;
            auto request = prepare_vr_achievement(item);
            lock.unlock();
            delivered = vr_bridge->ShowAchievement(std::move(request), settings->overlay_appearance.notification_duration_achievement);
        }
        if (!delivered || !settings->vr_overlay_config.suppress_desktop_achievements) {
            try_load_ach_icon(item.ach, !item.for_progress, settings->paginated_achievements_icons == 0);
            delivered |= submit_notification(item.for_progress ? notification_type::achievement_progress : notification_type::achievement,
                                item.ach.title + "\n" + item.ach.description, {}, &item.ach);
        }
        if (!delivered) break;
        if (!item.for_progress) notify_sound_user_achievement();
        achievement_queue.pop_front();
        next_achievement = std::chrono::steady_clock::now() +
            std::chrono::milliseconds(settings->achievement_notification_delay_ms);
    }
}

// Build only the glyphs required by this game and its translations. This
// private atlas is discarded after copying masks, so renderer resets and
// ClearTexData on the desktop atlas cannot invalidate VR text.
static void bake_vr_font(VRFont &output, ImFontConfig config, const std::string &path)
{
    ImFontAtlas atlas;
#if IMGUI_VERSION_NUM >= 19200
    // Choose the alpha format before the first font initializes the atlas.
    atlas.TexDesiredFormat = ImTextureFormat_Alpha8;
#endif
    auto *font = add_achievement_font(atlas, config, VR_FONT_EM, path, {});
    if (!font) return;
#if IMGUI_VERSION_NUM >= 19200
    auto *baked = font->GetFontBaked(VR_FONT_EM);
    if (!baked) return;
    // ImGui 1.92 rasterizes on demand. Load every requested glyph before
    // taking pixel pointers or UVs, since the texture can grow during lookup.
    const auto *ranges = config.GlyphRanges ? config.GlyphRanges : atlas.GetGlyphRangesDefault();
    for (; ranges[0]; ranges += 2) {
        for (unsigned int c = ranges[0]; c <= ranges[1]; ++c)
            baked->FindGlyph(static_cast<ImWchar>(c));
    }
    const auto *texture = atlas.TexData;
    if (!texture || !texture->Pixels || texture->Format != ImTextureFormat_Alpha8) return;
    const auto *pixels = texture->Pixels;
    const int width = texture->Width, height = texture->Height;
#else
    unsigned char *pixels = nullptr;
    int width = 0, height = 0;
    atlas.GetTexDataAsAlpha8(&pixels, &width, &height);
    if (!pixels) return;
    auto *baked = font;
#endif
    for (const auto &g : baked->Glyphs) {
        const int x = int(g.U0 * width + 0.5f);
        const int y = int(g.V0 * height + 0.5f);
        VRGlyph glyph{};
        glyph.width = int(g.U1 * width + 0.5f) - x;
        glyph.height = int(g.V1 * height + 0.5f) - y;
        glyph.advance = int(g.AdvanceX + 0.5f);
        glyph.top = int(g.Y0);
        glyph.left = int(g.X0);
        if (x < 0 || y < 0 || x + glyph.width > width || y + glyph.height > height ||
            glyph.width < 0 || glyph.height < 0 || glyph.advance <= 0) continue;
        glyph.alpha.reserve(size_t(glyph.height) * glyph.width);
        for (int row = 0; row < glyph.height; ++row) {
            auto *start = pixels + (y + row) * width + x;
            glyph.alpha.insert(glyph.alpha.end(), start, start + glyph.width);
        }
        output.emplace(static_cast<uint32_t>(g.Codepoint), std::move(glyph));
    }
}

void Steam_Overlay::load_vr_font()
{
    const auto &style = settings->overlay_appearance;
    const auto &title = style.font_override_ach_title.empty() ? style.font_override : style.font_override_ach_title;
    const auto &desc = style.font_override_ach_desc.empty() ? style.font_override : style.font_override_ach_desc;
    static_assert(VR_LANGUAGE_COUNT == TRANSLATION_NUMBER_OF_LANGUAGES);
    auto labels = vr_labels(current_language);
    // Keep the larger masks limited to this game's text and the selected locale.
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(fonts_atlas.GetGlyphRangesDefault());
    labels.visit([&](const std::string &text) { builder.AddText(text.c_str()); });
    for (const auto &ach : achievements) {
        builder.AddText(ach.title.c_str());
        builder.AddText(ach.description.c_str());
    }
    ImVector<ImWchar> vr_ranges;
    builder.BuildRanges(&vr_ranges);
    auto config = font_cfg;
    config.GlyphRanges = vr_ranges.Data;
    bake_vr_font(vr_bridge->font, config, title);
    if (desc != title) bake_vr_font(vr_bridge->description_font, config, desc);
    vr_bridge->ConfigurePreview(vr_toast_style(style), style.notification_duration_achievement, std::move(labels));
    vr_bridge->load_icon = [this](VRDashboardEntry &entry) {
        if (entry.name.empty() || settings->paginated_achievements_icons < 0) return true;
        std::unique_lock lock(global_mutex, std::try_to_lock);
        if (!lock) return false;
        const int handle = get_steam_client()->steam_user_stats->get_achievement_icon_handle(
            entry.name, entry.achieved, true);
        const auto *img = settings->get_image(handle);
        if (img && img->width > 0 && img->width == img->height && img->width <= 16384 &&
            img->data.size() == size_t(img->width)*img->height*4) {
            entry.icon_size = img->width;
            entry.icon_rgba = img->data;
        }
        return true;
    };
}

static std::string achievement_date(std::time_t time, const std::string &format)
{
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &time)) return {};
#else
    if (!localtime_r(&time, &local)) return {};
#endif
    char date[128]{};
    if (!std::strftime(date, sizeof(date), format.c_str(), &local))
        std::strftime(date, sizeof(date), "%Y/%m/%d - %H:%M:%S", &local);
    return date;
}

// Feed the VR dashboard tab: same ordering as the flat achievements window
// (unlocked by time desc, locked by global percentage desc). Hidden locked
// achievements resolve to the localized placeholder, like the flat list.
void Steam_Overlay::push_vr_dashboard_list()
{
    if (!vr_bridge) return;
    std::vector<VRDashboardEntry> entries;
    entries.reserve(achievements.size());
    achievement_order.refresh(achievements);

    auto append = [this, &entries](size_t i) {
        auto &x = achievements[i];
        VRDashboardEntry e{};
        bool hidden = x.hidden && !x.achieved;
        e.title = hidden ? vr_labels(current_language).hidden : x.title;
        e.description = hidden ? "" : x.description;
        e.achieved = x.achieved;
        e.name = x.name;
        e.hidden = hidden;
        if (!hidden) {
            e.progress = x.progress;
            e.max_progress = x.max_progress;
        }
        if (x.achieved && x.unlock_time)
            e.date = achievement_date(x.unlock_time, settings->overlay_appearance.ach_unlock_datetime_format);
        if (x.unlock_percentage >= 0.0f) {
            e.detail = achievement_effect::percentage_text(x.unlock_percentage);
            e.tier = achievement_effect::rarity(x.achieved, x.unlock_percentage);
        }
        entries.push_back(std::move(e));
    };
    for (size_t i : achievement_order.unlocked) append(i);
    for (size_t i : achievement_order.locked) append(i);

    const auto header = vr_labels(current_language).achievements + "  " +
        std::to_string(achievement_order.unlocked.size()) + " / " + std::to_string(achievements.size());
    vr_bridge->PushAchievementList(std::move(entries), header);
}

bool Steam_Overlay::try_load_ach_icon(Overlay_Achievement &ach, bool achieved, bool upload_new_icon_to_gpu)
{
    if (!_renderer) return false;
    if (settings->paginated_achievements_icons < 0) return false; // no icons are loaded anyway
    if (!settings->overlay_upload_achs_icons_to_gpu) return false; // don't upload anything to the GPU

    auto &icon_rsrc = achieved ? ach.icon : ach.icon_gray;
    if (!icon_rsrc) return false;
    if (icon_rsrc->GetResourceId() != 0) return true;

    // A cached CPU handle can be reattached immediately after a device reset.
    int &icon_handle = achieved ? ach.icon_handle : ach.icon_gray_handle;
    if (!upload_new_icon_to_gpu && icon_handle == Settings::UNLOADED_IMAGE_HANDLE) return false;
    if (icon_handle == Settings::INVALID_IMAGE_HANDLE) return false;
    std::unique_lock lock(global_mutex, std::try_to_lock);
    if (!lock) return false;
    if (Settings::UNLOADED_IMAGE_HANDLE == icon_handle) { // not loaded yet
        icon_handle = get_steam_client()->steam_user_stats->get_achievement_icon_handle(ach.name, achieved);
    }
    auto image_info = settings->get_image(icon_handle);
    if (image_info) {
        int icon_size = static_cast<int>(settings->overlay_appearance.icon_size);
        //icon_rsrc->SetAutoLoad(InGameOverlay::ResourceAutoLoad_t::OnUse);
        icon_rsrc->AttachResource((void*)image_info->data.c_str(), icon_size, icon_size);

        PRINT_DEBUG("'%s' (result=%i)", ach.name.c_str(), (int)icon_rsrc->GetResourceId() != 0);
    }

    return icon_rsrc->GetResourceId() != 0;
}

// Try to make this function as short as possible or it might affect game's fps.
void Steam_Overlay::overlay_render_proc()
{
    std::lock_guard lock(overlay_mutex);

    if (!Ready()) return;
    if (settings->backups) settings->backups->frame();
    if (playtime_counter && (stats.show_any_stats() || settings->playtime.record_total || show_overlay))
        playtime = playtime_counter->observe();
    apply_achievement_updates();

    if (vr_bridge) {
        vr_bridge->Tick();
        if ((vr_bridge->WantsToast() || vr_bridge->HasDashboard()) && !vr_font_loaded) {
            load_vr_font();
            vr_font_loaded = true;
        }
        if (vr_bridge->HasDashboard() && vr_dashboard_list_dirty) {
            push_vr_dashboard_list();
            vr_dashboard_list_dirty = false;
        }
    }
    process_achievement_queue();

    // Check for pending game update notification
    if (settings->pending_update_available) {
        std::string msg;
        if (settings->pending_update_version.size()) {
            msg = settings->pending_update_version;
            static const std::string steamdb_label = "(SteamDB Build ";
            auto pos = msg.find(steamdb_label);
            if (pos != std::string::npos) {
                auto build_start = pos + steamdb_label.size();
                auto build_end = msg.find(")", build_start);
                if (build_end != std::string::npos) {
                    msg = msg.substr(0, pos) + "("
                        + msg.substr(build_start, build_end - build_start) + ")";
                }
            }
        } else {
            msg = "Update available";
        }
        submit_notification(notification_type::game_update, msg);
        settings->pending_update_available = false;
    }

    poll_screenshot_hotkey();

    // optional controller (Home/Guide) toggle, checked alongside the keyboard hotkey
    poll_controller_toggle();

    // Poll background saves, the gallery and the renderer without waiting for disk I/O.
    process_captured_screenshots();

    if (show_overlay) {
        render_main_window();
        render_gallery_window();
    }

    // Pinned screenshot (always rendered when active, click-through when overlay closed)
    render_pinned_screenshot();
    if (show_overlay && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) remember_pins();

    if (notifications.size()) {
        ImGuiIO &io = ImGui::GetIO();
        build_notifications(io.DisplaySize.x, io.DisplaySize.y);
    }

    if (stats.show_any_stats()) {
        stats.render_stats(current_language, playtime);
    }

    load_next_ach_icon();
}

uint32 Steam_Overlay::apply_global_style_color()
{
    uint32 style_color_stack = 0;
    if ((settings->overlay_appearance.background_r >= 0) &&
        (settings->overlay_appearance.background_g >= 0) &&
        (settings->overlay_appearance.background_b >= 0) &&
        (settings->overlay_appearance.background_a >= 0)) {
        ImVec4 colorSet = ImVec4(
            settings->overlay_appearance.background_r,
            settings->overlay_appearance.background_g,
            settings->overlay_appearance.background_b,
            settings->overlay_appearance.background_a
        );
        ImGui::PushStyleColor(ImGuiCol_WindowBg, colorSet);
        style_color_stack += 1;
    }

    if ((settings->overlay_appearance.element_r >= 0) &&
        (settings->overlay_appearance.element_g >= 0) &&
        (settings->overlay_appearance.element_b >= 0) &&
        (settings->overlay_appearance.element_a >= 0)) {
        ImVec4 colorSet = ImVec4(
            settings->overlay_appearance.element_r,
            settings->overlay_appearance.element_g,
            settings->overlay_appearance.element_b,
            settings->overlay_appearance.element_a
        );
        ImGui::PushStyleColor(ImGuiCol_TitleBgActive, colorSet);
        ImGui::PushStyleColor(ImGuiCol_Button, colorSet);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, colorSet);
        ImGui::PushStyleColor(ImGuiCol_ResizeGrip, colorSet);
        style_color_stack += 4;
    }

    if ((settings->overlay_appearance.element_hovered_r >= 0) &&
        (settings->overlay_appearance.element_hovered_g >= 0) &&
        (settings->overlay_appearance.element_hovered_b >= 0) &&
        (settings->overlay_appearance.element_hovered_a >= 0)) {
        ImVec4 colorSet = ImVec4(
            settings->overlay_appearance.element_hovered_r,
            settings->overlay_appearance.element_hovered_g,
            settings->overlay_appearance.element_hovered_b,
            settings->overlay_appearance.element_hovered_a
        );
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colorSet);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, colorSet);
        ImGui::PushStyleColor(ImGuiCol_ResizeGripHovered, colorSet);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, colorSet);
        style_color_stack += 4;
    }

    if ((settings->overlay_appearance.element_active_r >= 0) &&
        (settings->overlay_appearance.element_active_g >= 0) &&
        (settings->overlay_appearance.element_active_b >= 0) &&
        (settings->overlay_appearance.element_active_a >= 0)) {
        ImVec4 colorSet = ImVec4(
            settings->overlay_appearance.element_active_r,
            settings->overlay_appearance.element_active_g,
            settings->overlay_appearance.element_active_b,
            settings->overlay_appearance.element_active_a
        );
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, colorSet);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, colorSet);
        ImGui::PushStyleColor(ImGuiCol_ResizeGripActive, colorSet);
        ImGui::PushStyleColor(ImGuiCol_Header, colorSet);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, colorSet);
        style_color_stack += 5;
    }

    return style_color_stack;
}

// Try to make this function as short as possible or it might affect game's fps.
void Steam_Overlay::render_main_window()
{
    char tmp[TRANSLATION_BUFFER_SIZE]{};
    snprintf(tmp, sizeof(tmp), translationRenderer[current_language], (_renderer == nullptr ? "Unknown" : _renderer->GetLibraryName()));
    std::string windowTitle{};
    // Note: don't translate this, project and author names are nouns, they must be kept intact for proper referral
    // think of it as translating "Protobuf - Google"
    windowTitle.append("Ingame Overlay project - Nemirtingas (").append(tmp).append(")");

    bool show = true;

    ImGuiIO &io = ImGui::GetIO();

    ImGui::PushFont(font_default);
    uint32 style_color_stack = apply_global_style_color();

    ImGui::SetNextWindowPos({ 0, 0 });
    ImGui::SetNextWindowSize({ io.DisplaySize.x, io.DisplaySize.y });
    if (ImGui::Begin(windowTitle.c_str(), &show,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoBringToFrontOnFocus)) {
        if (show_user_info) {
            ImGui::LabelText("##playinglabel", translationUserPlaying[current_language],
                settings->get_local_name(),
                settings->get_local_steam_id().ConvertToUint64(),
                settings->get_local_game_id().AppID());

            const auto &time = settings->playtime;
            const auto &style = settings->overlay_appearance;
            if (time.record_total && playtime_counter && style.show_playtime_in_user_info) {
                char total_buf[64]{};
                std::snprintf(total_buf, sizeof(total_buf), translationTotalTime[current_language],
                    unsigned(playtime.total / 3600), unsigned((playtime.total % 3600) / 60));
                ImGui::TextWrapped(translationTotalTimeText[current_language],
                                   total_buf, playtime_duration(playtime.session).c_str());
                const auto &labels = playtime_labels[current_language];
                std::string details;
                auto append = [&](const char *label, const std::string &value) {
                    if (!details.empty()) details += "   |   ";
                    details += label;
                    details += "  ";
                    details += value;
                };
                if (style.show_active_time) append(labels.active, playtime_duration(playtime.active));
                if (style.show_paused_time) append(labels.paused, playtime_duration(playtime.paused));
                if (time.record_count) append(labels.sessions, std::to_string(playtime.sessions));
                if (!details.empty()) ImGui::TextWrapped("%s", details.c_str());
                details.clear();
                if (time.record_last_date)
                    append(labels.last, playtime.last_date ? achievement_date(*playtime.last_date, "%Y-%m-%d %H:%M") : "--");
                if (time.record_last_duration)
                    append(time.record_last_date ? labels.duration : labels.last,
                           playtime.last_duration ? playtime_duration(*playtime.last_duration) : "--");
                if (!details.empty()) ImGui::TextWrapped("%s", details.c_str());
                if (playtime.storage_error) ImGui::TextWrapped("%s", labels.error);
            }
        }

        ImGui::Spacing();

        if (settings->overlay_show_button_user_info) {
            ImGui::SameLine();
            // user clicked on "toggle user info"
            if (ImGui::Button(translationToggleUserInfo[current_language])) {
                show_user_info = !show_user_info;
            }
        }

        if (settings->overlay_show_button_achievements) {
            ImGui::SameLine();
            // user clicked on "show achievements"
            if (ImGui::Button(translationShowAchievements[current_language])) {
                show_achievements = !show_achievements;
            }
        }

        if (settings->overlay_show_button_test_achievement) {
            ImGui::SameLine();
            // user clicked on "test achievement"
            if (ImGui::Button(translationTestAchievement[current_language])) {
                show_test_achievement();
            }
        }

        if (settings->overlay_show_button_copy_id) {
            ImGui::SameLine();
            // user clicked on "copy id" on themselves
            if (ImGui::Button(translationCopyId[current_language])) {
                auto friend_id_str = std::to_string(settings->get_local_steam_id().ConvertToUint64());
                ImGui::SetClipboardText(friend_id_str.c_str());
            }
        }

        if (settings->overlay_show_button_screenshots) {
            ImGui::SameLine();
            // user clicked on "Screenshots"
            if (ImGui::Button(translationScreenshots[current_language])) {
                show_screenshots_window = !show_screenshots_window;
            }
		}

        if (settings->overlay_show_button_history) {
            ImGui::SameLine();
            // user clicked on "notification history"
            if (ImGui::Button(translationHistory[current_language])) {
                show_notification_history = !show_notification_history;
            }
        }

        if (settings->overlay_show_button_settings) {
            ImGui::SameLine();
            // user clicked on "settings"
            if (ImGui::Button(translationSettings[current_language])) {
                show_settings = !show_settings;
            }
        }

        if (settings->overlay_show_button_steam_page) {
            ImGui::SameLine();
            // user clicked on "steam page"
            if (ImGui::Button("Steam Page")) {
                std::string url = "https://store.steampowered.com/app/"
                    + std::to_string(settings->get_local_game_id().AppID());
#ifdef __WINDOWS__
                ShellExecuteA(NULL, "open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
#elif defined(__linux__)
                std::string cmd = "xdg-open \"" + url + "\"";
                std::system(cmd.c_str());
#elif defined(__APPLE__)
                std::string cmd = "open \"" + url + "\"";
                std::system(cmd.c_str());
#endif
            }
        }

        ImGui::Spacing();
        ImGui::Spacing();
        // user clicked on "FPS"
        if (settings->overlay_show_checkbox_fps) {
            ImGui::SameLine();
            if (ImGui::Checkbox(translationFpsCheckbox[current_language], &stats.show_fps)) {
                stats.reset_samples();
                allow_renderer_frame_processing(stats.show_fps);
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("1% Low", &stats.show_fps_low)) {
                stats.reset_samples();
                allow_renderer_frame_processing(stats.show_fps_low);
            }
        }
        
        // user clicked on "Frametime"
        ImGui::SameLine();
        if (settings->overlay_show_checkbox_frametime) {
            if (ImGui::Checkbox(translationFrametimeCheckbox[current_language], &stats.show_frametime)) {
                stats.reset_samples();
                allow_renderer_frame_processing(stats.show_frametime);
            }
        }
        
        // user clicked on "Playtime"
        ImGui::SameLine();
        if (settings->overlay_show_checkbox_playtime) {
            if (ImGui::Checkbox(translationPlaytimeCheckbox[current_language], &stats.show_playtime)) {
                allow_renderer_frame_processing(stats.show_playtime);
            }
        }
        
        ImGui::Spacing();
        ImGui::Spacing();

        if (auto *backups = settings->backups) {
            using Status = save_backup::Status;
            const bool es = current_language == 22 || current_language == 23;
            auto status = backups->status();
            ImGui::BeginDisabled(status == Status::running || status == Status::waiting);
            if (ImGui::Button(es ? "Crear copia de seguridad" : "Back up saves")) {
                backups->request_manual();
                status = backups->status();
            }
            ImGui::EndDisabled();
            const char *message = nullptr;
            switch (status) {
            case Status::waiting: message = es ? "Copia pendiente" : "Backup queued"; break;
            case Status::running: message = es ? "Guardando copia..." : "Backing up..."; break;
            case Status::saved: message = es ? "Copia guardada" : "Backup saved"; break;
            case Status::unchanged: message = es ? "Sin cambios desde la última copia automática" : "No changes since the last automatic backup"; break;
            case Status::empty: message = es ? "No hay archivos para copiar" : "No files to back up"; break;
            case Status::failed: message = es ? "No se pudo guardar la copia" : "Backup failed"; break;
            case Status::cleanup_failed:
                message = es ? "Copia guardada. No se pudieron limpiar las anteriores."
                             : "Backup saved. Could not clean up previous backups.";
                break;
            default: break;
            }
            if (message) {
                ImGui::SameLine();
                ImGui::TextWrapped("%s", message);
            }
            ImGui::Spacing();
        }

        // --- Notification history panel ---
        if (show_notification_history) {
            if (ImGui::Button(translationClearAll[current_language])) {
                notification_history.clear();
                notification_history_cache.clear();
                notification_history_cache_dirty = false;
            }
            ImGui::Separator();
            if (notification_history.empty()) {
                ImGui::TextDisabled(translationNoNotification[current_language]);
            } else {
                ImGui::BeginChild("##history_scroll", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 10), true);

                // Rebuild cache only when history actually changes
                if (notification_history_cache_dirty) {
                    notification_history_cache.clear();
                    notification_history_cache.reserve(notification_history.size());

                    for (auto it = notification_history.rbegin(); it != notification_history.rend(); ++it) {
                        // Format timestamp HH:MM:SS in local timezone
                        const time_t total_sec = std::chrono::duration_cast<std::chrono::seconds>(it->timestamp).count();
                        struct tm local_tm_buf{};
#ifdef _WIN32
                        localtime_s(&local_tm_buf, &total_sec);
#else
                        localtime_r(&total_sec, &local_tm_buf);
#endif
                        const auto hr = local_tm_buf.tm_hour;
                        const auto min = local_tm_buf.tm_min;
                        const auto sec = local_tm_buf.tm_sec;

                        // Type label
                        const char *type_label = "?";
                        switch ((notification_type)it->type) {
                            case notification_type::message: type_label = translationHistoryChat[current_language]; break;
                            case notification_type::invite: type_label = translationHistoryInvite[current_language]; break;
                            case notification_type::achievement: type_label = translationHistoryAchievement[current_language]; break;
                            case notification_type::achievement_progress: type_label = translationHistoryProgress[current_language]; break;
                            case notification_type::auto_accept_invite: type_label = translationHistoryAutoInvite[current_language]; break;
                            case notification_type::game_update: type_label = "Update"; break;
                            case notification_type::screenshot: type_label = translationHistoryScreenshot[current_language]; break;
                        }

                        // For achievements the message contains "title\ndescription"
                        // Replace newline with inline separator for compact display
                        std::string display_msg = it->message;
                        if (it->type == static_cast<uint8>(notification_type::achievement) ||
                            it->type == static_cast<uint8>(notification_type::achievement_progress)) {
                            size_t pos = display_msg.find('\n');
                            if (pos != std::string::npos) {
                                display_msg.replace(pos, 1, pos + 1 == display_msg.size() ? "" : " \xE2\x80\x94 ");
                            }
                        }

                        std::string line = (std::ostringstream{}
                            << "[" << std::setw(2) << std::setfill('0') << hr << ":"
                            << std::setw(2) << std::setfill('0') << min << ":"
                            << std::setw(2) << std::setfill('0') << sec << "] "
                            << type_label << "  "
                            << display_msg).str();

                        notification_history_cache.push_back(std::move(line));
                    }
                    notification_history_cache_dirty = false;
                }

                // Render from cache
                for (const auto &line : notification_history_cache) {
                    ImGui::TextWrapped("%s", line.c_str());
                    ImGui::Separator();
                }
                ImGui::EndChild();
            }
        }

        ImGui::LabelText("##label", "%s", translationFriends[current_language]);

        if (!friends.empty()) {
            if (i_have_lobby) {
                std::string inviteAll(translationInviteAll[current_language]);
                inviteAll.append("##PopupInviteAllFriends");
                if (ImGui::Button(inviteAll.c_str())) { // if btn clicked
                    invite_all_friends_clicked = true;
                }
            }

            if (ImGuiHelper_BeginListBox("##label", static_cast<int>(friends.size()))) {
                std::for_each(friends.begin(), friends.end(), [this](std::pair<Friend const, friend_window_state> &i) {
                    ImGui::PushID(i.second.id-base_friend_window_id+base_friend_item_id);

                    ImGui::Selectable(i.second.window_title.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick);
                    build_friend_context_menu(i.first, i.second);
                    if (ImGui::IsItemClicked() && ImGui::IsMouseDoubleClicked(0)) {
                        i.second.window_state |= window_state_show;
                    }

                    ImGui::PopID();

                    build_friend_window(i.first, i.second);
                });
                ImGui::EndListBox();
            }
        }

        // user clicked on "show achievements" button
        if (show_achievements && achievements.size()) {
            ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 32, ImGui::GetFontSize() * 32), ImVec2(8192, 8192));
            ImGui::SetNextWindowBgAlpha(1.0f);
            ImGui::SetNextWindowPos(ImVec2(ImGui::GetFontSize() * 4, std::max(ImGui::GetFontSize() * 10, io.DisplaySize.y * 0.15f)), ImGuiCond_FirstUseEver);
            if (ImGui::Begin(translationAchievementWindow[current_language], &show_achievements)) {
                achievement_order.refresh(achievements);
                const auto &unlocked_idx = achievement_order.unlocked;
                const auto &locked_idx = achievement_order.locked;

                // Keep the summary visible when scrolling or collapsing either section.
                const size_t total = achievements.size();
                const size_t unlocked = unlocked_idx.size();
                const double completion = 100.0 * unlocked / total;
                ImGui::TextWrapped("%s  %zu / %zu   (%.1f%%)", translationUnlocked[current_language],
                    unlocked, total, unlocked == total ? 100.0 : (std::min)(99.9, completion));
                ImGui::BeginChild(translationAchievements[current_language]);

                // Lambda to render a single achievement card
                auto render_ach = [this](Overlay_Achievement &x) {
                    const bool achieved = x.achieved;
                    const bool hidden = x.hidden && !achieved;
                    const auto tier = achievement_effect::rarity(achieved, x.unlock_percentage);

                    // Load only the icon matching the current state.
                    // The other variant is loaded by the background pagination or on state change.
                    const bool has_icon = try_load_ach_icon(x, achieved, settings->paginated_achievements_icons == 0);

                    ImGui::Separator();

                    bool could_create_ach_table_entry = false;
                    if (has_icon) {
                        if (ImGui::BeginTable(x.name.c_str(), 2)) {
                            could_create_ach_table_entry = true;

                            ImGui::TableSetupColumn("imgui_table_image", ImGuiTableColumnFlags_WidthFixed, settings->overlay_appearance.icon_size);
                            ImGui::TableSetupColumn("imgui_table_text");
                            ImGui::TableNextRow(ImGuiTableRowFlags_None, settings->overlay_appearance.icon_size);

                            ImGui::TableSetColumnIndex(0);
                            auto *icon_rsrc = achieved ? x.icon : x.icon_gray;
                            ImGui::Image(
                                icon_rsrc->GetResourceId(),
                                ImVec2(settings->overlay_appearance.icon_size, settings->overlay_appearance.icon_size)
                            );

                            if (tier != Rarity::common) {
                                const ImVec2 icon_min = ImGui::GetItemRectMin();
                                const ImVec2 icon_max = ImGui::GetItemRectMax();
                                ImDrawList* dl = ImGui::GetWindowDrawList();
                                // Glowing border: a solid inner line + a few semi-transparent
                                // concentric outlines expanding outward, fading to transparent.
                                const float rounding = settings->overlay_appearance.notification_rounding;
                                const int   steps = 3;
                                const float step_px = 1.5f;
                                const float max_expand = step_px * (float)steps;
                                // Clip to the child window bounds on Y so the glow doesn't
                                // bleed when the achievement scrolls out of view, but still
                                // extend past the table cell on X for the full glow width.
                                const ImVec2 win_min = ImGui::GetWindowPos();
                                const ImVec2 win_max = ImVec2(
                                    win_min.x + ImGui::GetWindowWidth(),
                                    win_min.y + ImGui::GetWindowHeight());
                                dl->PushClipRect(
                                    ImVec2(icon_min.x - max_expand, (std::max)(icon_min.y - max_expand, win_min.y)),
                                    ImVec2(icon_max.x + max_expand, (std::min)(icon_max.y + max_expand, win_max.y)),
                                    false);
                                for (int i = steps; i >= 1; --i) {
                                    float expand = step_px * (float)i;
                                    ImVec2 lo(icon_min.x - expand, icon_min.y - expand);
                                    ImVec2 hi(icon_max.x + expand, icon_max.y + expand);
                                    int a = (int)(90.0f * (1.0f - (float)(i - 1) / (float)steps));
                                    dl->AddRect(lo, hi, achievement_glow(tier, a), rounding + expand, 0, 2.0f);
                                }
                                // Solid bright inner line
                                dl->AddRect(icon_min, icon_max,
                                            achievement_edge(tier, 220), rounding, 0, 2.0f);
                                dl->PopClipRect();
                            }

                            ImGui::TableSetColumnIndex(1);
                            // the next column is the achievement text below
                        }
                    }

                    draw_achievement_title(hidden ? translationHiddenAchievement[current_language] : x.title.c_str(),
                        settings->overlay_appearance.font_ach_title_bold, false);
                    if (x.unlock_percentage >= 0.0f) {
                        const auto percentage = achievement_effect::percentage_text(x.unlock_percentage);
                        const char *pct_buf = percentage.c_str();
                        ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(pct_buf).x);
                        if (tier != Rarity::common) {
                            const ImU32 color = tier == Rarity::legendary ? achievement_edge(tier, 255) : achievement_glow(tier, 255);
                            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s", pct_buf);
                        } else {
                            ImGui::TextDisabled("%s", pct_buf);
                        }
                    }

                    if (hidden) {
                        ImGui::PushID(&x);
                        ImGui::SmallButton(translationShow[current_language]);
                        bool show = ImGui::IsItemActive();
                        ImGui::PopID();

                        if (show) {
                            draw_achievement_title(x.title.c_str(), settings->overlay_appearance.font_ach_title_bold, true);
                            ImGui::TextWrapped("%s", x.description.c_str());
                        }
                    } else {
                        ImGui::TextWrapped("%s", x.description.c_str());
                    }

                    if (achieved) {
                        const auto date = achievement_date(x.unlock_time, settings->overlay_appearance.ach_unlock_datetime_format);
                        ImGui::TextColored(ImVec4(0, 255, 0, 255), translationAchievedOn[current_language], date.c_str());
                    } else {
                        ImGui::TextColored(ImVec4(255, 0, 0, 255), "%s", translationNotAchieved[current_language]);
                    }

                    add_ach_progressbar(x);

                    if (could_create_ach_table_entry) ImGui::EndTable();

                    ImGui::Separator();
                };

                auto render_section = [&](const std::vector<size_t> &indices, desktop_achievements::Rows &rows) {
                    const float start = ImGui::GetCursorPosY();
                    const float top = ImGui::GetScrollY() - start;
                    const float estimate = (std::max)(settings->overlay_appearance.icon_size,
                        3.0f * ImGui::GetTextLineHeightWithSpacing()) + 2.0f * ImGui::GetStyle().ItemSpacing.y;
                    rows.prepare(indices.size(), ImGui::GetContentRegionAvail().x, estimate);
                    rows.visible(top, top + ImGui::GetWindowHeight(), [&](size_t i, float y) {
                        ImGui::SetCursorPosY(start + y);
                        const float before = ImGui::GetCursorPosY();
                        render_ach(achievements[indices[i]]);
                        return (std::max)(1.0f, ImGui::GetCursorPosY() - before);
                    });
                    // Reserve the entire section for the scrollbar and the next header.
                    const float remaining = start + rows.offsets.back() - ImGui::GetCursorPosY();
                    if (remaining > 0.0f)
                        ImGui::Dummy(ImVec2(0, (std::max)(0.0f, remaining - ImGui::GetStyle().ItemSpacing.y)));
                };

                // --- Unlocked section ---
                if (ImGui::CollapsingHeader(translationUnlocked[current_language], settings->overlay_appearance.unlocked_expanded ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None)) {
                    if (unlocked_idx.empty()) {
                        ImGui::TextDisabled("%s", translationNoUnlockedAchievements[current_language]);
                    } else {
                        render_section(unlocked_idx, achievement_order.unlocked_rows);
                    }
                }

                // --- Locked section ---
                if (ImGui::CollapsingHeader(translationLocked[current_language], settings->overlay_appearance.locked_expanded ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None)) {
                    if (locked_idx.empty()) {
                        ImGui::TextDisabled("%s", translationAllAchievementsUnlocked[current_language]);
                    } else {
                        render_section(locked_idx, achievement_order.locked_rows);
                    }
                }

                ImGui::EndChild();
            }

            ImGui::End();
        }

        // user clicked on "settings" button
        if (show_settings) {
            ImGui::SetNextWindowBgAlpha(1.0f);
            if (ImGui::Begin(translationGlobalSettingsWindow[current_language], &show_settings)) {
                ImGui::Text("%s", translationGlobalSettingsWindowDescription[current_language]);

                ImGui::Separator();

                ImGui::Text("%s", translationUsername[current_language]);
                ImGui::SameLine();
                ImGui::InputText("##username", username_text, sizeof(username_text), 0);

                ImGui::Separator();

                ImGui::Text("%s", translationLanguage[current_language]);
                ImGui::ListBox("##language", &current_language, valid_languages, sizeof(valid_languages) / sizeof(valid_languages[0]), 7);
                ImGui::Text(translationSelectedLanguage[current_language], valid_languages[current_language]);

                ImGui::Separator();

                // VR toast setup lives in the SteamVR dashboard tab
                // ("Toast Setup" view), not here.
                {
                    bool vr_detected = vr_bridge && vr_bridge->IsActive();
                    ImGui::Text("VR achievements: %s", vr_detected ? "HMD active (see dashboard tab)" : "flat / no runtime");
                }

                ImGui::Separator();

                ImGui::Text("%s", translationRestartTheGameToApply[current_language]);
                if (ImGui::Button(translationSave[current_language])) {
                    save_settings = true;
                    show_settings = false;
                }
            }

            ImGui::End();
        }

        // we have a url to open/display
        if (show_url.size()) {
            std::string url = show_url;
            bool show = true;
            ImGui::SetNextWindowBgAlpha(1.0f);
            if (ImGui::Begin(URL_WINDOW_NAME, &show)) {
                ImGui::Text("%s", translationSteamOverlayURL[current_language]);
                ImGui::Spacing();

                ImGui::PushItemWidth(ImGui::CalcTextSize(url.c_str()).x + 20);
                ImGui::InputText("##url_copy", (char *)url.data(), url.size(), ImGuiInputTextFlags_ReadOnly);
                ImGui::PopItemWidth();

                ImGui::Spacing();
                if (ImGui::Button(translationClose[current_language]) || !show)
                    show_url = "";
                // ImGui::SetWindowSize(ImVec2(ImGui::CalcTextSize(url.c_str()).x + 10, 0));
            }

            ImGui::End();
        }

        bool show_warning = warn_local_save || warn_bad_appid;
        if (show_warning) {
            ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 32, ImGui::GetFontSize() * 32), ImVec2(8192, 8192));
            ImGui::SetNextWindowFocus();
            ImGui::SetNextWindowBgAlpha(1.0f);
            if (ImGui::Begin(translationWarning[current_language], &show_warning)) {
                if (warn_bad_appid) {
                    ImGui::TextColored(ImVec4(255, 0, 0, 255),
                        "%s %s %s",
                        translationWarning[current_language], translationWarning[current_language], translationWarning[current_language]);
                    ImGui::TextWrapped("%s", translationWarningDescription_badAppid[current_language]);
                    ImGui::TextColored(ImVec4(255, 0, 0, 255),
                        "%s %s %s",
                        translationWarning[current_language], translationWarning[current_language], translationWarning[current_language]);
                }
                if (warn_local_save) {
                    ImGui::TextColored(ImVec4(255, 0, 0, 255),
                        "%s %s %s",
                        translationWarning[current_language], translationWarning[current_language], translationWarning[current_language]);
                    ImGui::TextWrapped("%s", translationWarningDescription_localSave[current_language]);
                    ImGui::TextColored(ImVec4(255, 0, 0, 255),
                        "%s %s %s",
                        translationWarning[current_language], translationWarning[current_language], translationWarning[current_language]);
                }
            }

            ImGui::End();
            // if button closed, don't show the warning again
            if (!show_warning) {
                warn_local_save = false;
                warn_bad_appid = false;
            }
        }
    }

    ImGui::End();

    if (style_color_stack) ImGui::PopStyleColor(style_color_stack);
    ImGui::PopFont();

    if (!show) {
        ShowOverlay(false);
    }

}

void Steam_Overlay::load_next_ach_icon()
{
    // this function only works when icons pagination is active, request-based loading is not supported too (pagination=0)
    if (!settings->overlay_upload_achs_icons_to_gpu || settings->paginated_achievements_icons <= 0 || achievements.empty()) return;

    // A single pass per renderer generation. Stats loads CPU images in batches,
    // so defer an unfinished handle without spinning or skipping it permanently.
    const size_t index = last_loaded_ach_icon / 2;
    if (index >= achievements.size() || std::chrono::steady_clock::now() < next_icon_attempt) return;
    auto &ach = achievements[index];
    const bool earned = (last_loaded_ach_icon % 2) == 0;
    auto *resource = earned ? ach.icon : ach.icon_gray;
    const int &handle = earned ? ach.icon_handle : ach.icon_gray_handle;
    if (resource && !try_load_ach_icon(ach, earned, true) && handle == Settings::UNLOADED_IMAGE_HANDLE) {
        next_icon_attempt = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
        return;
    }
    ++last_loaded_ach_icon;
}

void Steam_Overlay::SetupOverlay()
{
    if (settings->disable_overlay) return;

    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

    bool not_called_yet = false;
    if (setup_overlay_called.compare_exchange_weak(not_called_yet, true)) {
        if (!vr_bridge && settings->vr_overlay_config.enable_vr_overlay) {
            vr_bridge = std::make_unique<VROverlayBridge>(settings->vr_overlay_config);
        }
        if (settings->overlay_hook_delay_sec > 0) {
            PRINT_DEBUG("waiting %i seconds", settings->overlay_hook_delay_sec);
            renderer_detector_delay_thread.start();
        } else {
            // "HITMAN 3" fails if the detector was started later (after a delay)
            // so request the renderer detector immediately (the old behavior)
            request_renderer_detector();
            renderer_hook_init_thread.start();
        }
    }
}

void Steam_Overlay::UnSetupOverlay()
{
    if (settings->disable_overlay) return;

    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

    bool already_called = true;
    if (setup_overlay_called.compare_exchange_weak(already_called, false)) {
        is_ready = false;

        vr_bridge.reset();
        vr_font_loaded = false;
        achievement_queue.clear();
        {
            std::lock_guard updates_lock(achievement_updates_mutex);
            achievement_updates.clear();
            pending_percentages.clear();
        }
        notifications.clear();
        next_achievement = {};

        renderer_hook_init_thread.kill();
        renderer_detector_delay_thread.kill();

        // stop internal frame processing & restore cursor
        if (_renderer) {
            // for some reason this gets triggered after the overlay instance has been destroyed
            // I assume because the game de-initializes DX later after closing Steam APIs
            // this hacky solution just sets it to an empty function
            _renderer->SetScreenshotCallback(nullptr, nullptr);
            screenshot_api->attach(false);
            if (screenshot_in_flight.exchange(false)) screenshot_api->capture_failed();
            _renderer->OverlayHookReady = [](InGameOverlay::OverlayHookState){};
            _renderer->OverlayProc = [](){};

            allow_renderer_frame_processing(false, true);
            renderer_frame_processing_requests = 0;
            obscure_game_input(false);

            PRINT_DEBUG("releasing any images resources");
            for (auto &ach : achievements) {
                if (ach.icon && ach.icon->GetResourceId() != 0) {
                    ach.icon->Unload();
                }

                if (ach.icon_gray && ach.icon_gray->GetResourceId() != 0) {
                    ach.icon_gray->Unload();
                }
            }

            achievements.clear();
            last_loaded_ach_icon = 0;

            remember_pins();
            gallery.shutdown();
            pinned_screenshots.clear();
            set_preview({});
            preview_open_active = false;

            // manually calling this dtor looks bad, but it actually prevents a lot of crashes on exit, don't remove it!
            // many DX12 games will crash on exit if the hook wasn't manually removed (ex appid 2933080, 1583230)
            _renderer->~RendererHook_t();
            _renderer = nullptr;
        }

        cleanup_renderer_hook();
    }

    PRINT_DEBUG("done *********");
}

bool Steam_Overlay::Ready() const
{
    return !settings->disable_overlay && is_ready && late_init_imgui;
}

bool Steam_Overlay::NeedPresent() const
{
    PRINT_DEBUG_ENTRY();
    return !settings->disable_overlay;
}

void Steam_Overlay::SetNotificationPosition(ENotificationPosition eNotificationPosition)
{
    if (settings->disable_overlay) return;

    PRINT_DEBUG("%i", (int)eNotificationPosition);
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

    notif_position = eNotificationPosition;
}

void Steam_Overlay::SetNotificationInset(int nHorizontalInset, int nVerticalInset)
{
    if (settings->disable_overlay) return;

    PRINT_DEBUG("x=%i y=%i", nHorizontalInset, nVerticalInset);
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

    h_inset = (std::max)(0, nHorizontalInset);
    v_inset = (std::max)(0, nVerticalInset);
}

void Steam_Overlay::OpenOverlayInvite(CSteamID lobbyId)
{
    PRINT_DEBUG("%llu", lobbyId.ConvertToUint64());
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return;

    // remember the lobby the game wants the invitations to be sent to,
    // the actual invite happens later when the user clicks "invite" on a friend
    if (lobbyId.IsValid()) {
        invite_lobby_id = lobbyId.ConvertToUint64();
    }
    ShowOverlay(true);
}

void Steam_Overlay::OpenOverlay(const char* pchDialog)
{
    PRINT_DEBUG("TODO '%s'", pchDialog);
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return;

    // TODO: Show pages depending on pchDialog
    if ((strncmp(pchDialog, "Friends", sizeof("Friends") - 1) == 0) && (settings->overlayAutoAcceptInvitesCount() > 0)) {
        PRINT_DEBUG("won't open overlay's friends list because some friends are defined in the auto accept list");
        add_auto_accept_invite_notification();
    } else {
        ShowOverlay(true);
    }
}

void Steam_Overlay::OpenOverlayWebpage(const char* pchURL)
{
    PRINT_DEBUG("TODO '%s'", pchURL);
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return;

    show_url = pchURL;
    ShowOverlay(true);
}

bool Steam_Overlay::ShowOverlay() const
{
    return show_overlay;
}

void Steam_Overlay::ShowOverlay(bool state)
{
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready() || show_overlay == state) return;

    show_overlay = state;
    overlay_state_changed = true;

    PRINT_DEBUG("%i", (int)state);

    Steam_Overlay::allow_renderer_frame_processing(state);
    Steam_Overlay::obscure_game_input(state);

}

void Steam_Overlay::SetLobbyInvite(Friend friendId, uint64 lobbyId)
{
    PRINT_DEBUG("%" PRIu64 " %llu", friendId.id(), lobbyId);
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return;

    auto i = friends.find(friendId);
    if (i != friends.end())
    {
        auto& frd = i->second;
        frd.lobbyId = lobbyId;
        frd.window_state |= window_state_lobby_invite;
        // Make sure don't have rich presence invite and a lobby invite (it should not happen but who knows)
        frd.window_state &= ~window_state_rich_invite;
        add_invite_notification(*i);
        notify_sound_user_invite(i->second);
    }
}

void Steam_Overlay::SetRichInvite(Friend friendId, const char* connect_str)
{
    PRINT_DEBUG("%" PRIu64 " '%s'", friendId.id(), connect_str);
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);
    if (!Ready()) return;

    auto i = friends.find(friendId);
    if (i != friends.end())
    {
        auto& frd = i->second;
        strncpy(frd.connect, connect_str, k_cchMaxRichPresenceValueLength - 1);
        frd.window_state |= window_state_rich_invite;
        // Make sure don't have rich presence invite and a lobby invite (it should not happen but who knows)
        frd.window_state &= ~window_state_lobby_invite;
        add_invite_notification(*i);
        notify_sound_user_invite(i->second);
    }
}

void Steam_Overlay::FriendConnect(Friend _friend)
{
    if (settings->disable_overlay) return;

    PRINT_DEBUG("%" PRIu64 "", _friend.id());
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

    // players connections might happen earlier before the overlay is ready
    // we don't want to miss them
    //if (!Ready()) return;

    int id = find_free_friend_id(friends);
    if (id != 0) {
        auto& item = friends[_friend];
        item.window_title = std::move(_friend.name() + " " + translationPlaying[current_language] + " " + std::to_string(_friend.appid()));
        item.window_state = window_state_none;
        item.id = id;
        memset(item.chat_input, 0, max_chat_len);
        item.joinable = false;
    } else {
        PRINT_DEBUG("error no free id to create a friend window");
    }
}

void Steam_Overlay::FriendDisconnect(Friend _friend)
{
    if (settings->disable_overlay) return;

    PRINT_DEBUG("%" PRIu64 "", _friend.id());
    std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

    // players connections might happen earlier before the overlay is ready
    // we don't want to miss them
    //if (!Ready()) return;

    auto it = friends.find(_friend);
    if (it != friends.end())
        friends.erase(it);
}

// show a notification when the user unlocks an achievement
void Steam_Overlay::AddAchievementNotification(const std::string &ach_name, nlohmann::json const &ach, bool for_progress)
{
    if (settings->disable_overlay) return;

    // Never wait for overlay_mutex while a Steam callback owns global_mutex.
    // Preserve events received before load_achievements_data().
    try {
        AchievementUpdate update{ach_name, ach.value("earned", false), for_progress,
            ach.value("earned_time", uint32{}), ach.value("progress", uint32{}), ach.value("max_progress", uint32{})};
        std::lock_guard lock(achievement_updates_mutex);
        achievement_updates.push_back(std::move(update));
    } catch (const nlohmann::json::exception &) {
        PRINT_DEBUG("invalid achievement data for '%s'", ach_name.c_str());
    }
}

void Steam_Overlay::UpdateAchievementPercentages(std::map<std::string, float> percentages)
{
    if (settings->disable_overlay) return;
    std::lock_guard lock(achievement_updates_mutex);
    pending_percentages.swap(percentages);
}

void Steam_Overlay::apply_achievement_updates()
{
    std::unique_lock lock(achievement_updates_mutex);
    if (achievement_updates.empty() && pending_percentages.empty()) return;
    std::map<std::string, float> percentages;
    std::vector<AchievementUpdate> updates;
    updates.swap(achievement_updates);
    percentages.swap(pending_percentages);
    lock.unlock();

    if (!percentages.empty()) {
        auto refresh = [&](Overlay_Achievement &ach) {
            const auto pct = percentages.find(ach.name);
            if (pct != percentages.end()) ach.unlock_percentage = pct->second;
        };
        for (auto &ach : achievements) refresh(ach);
        for (auto &item : achievement_queue) if (!item.ach.preview) refresh(item.ach);
        achievement_order.dirty = vr_dashboard_list_dirty = true;
    }
    for (const auto &event : updates) {
        auto it = std::find_if(achievements.begin(), achievements.end(),
            [&event](const auto &a) { return a.name == event.name; });
        if (it == achievements.end()) continue;
        if (it->achieved != event.earned || it->unlock_time != event.unlock_time)
            achievement_order.dirty = true;
        it->achieved = event.earned;
        it->unlock_time = event.unlock_time;
        it->progress = event.progress;
        it->max_progress = event.max_progress;
        vr_dashboard_list_dirty = true;

        if (event.for_progress ? (!event.earned && !settings->disable_overlay_achievement_progress) : event.earned)
            post_achievement_notification(*it, event.for_progress);
    }
}

// -- steam run callbacks --
void Steam_Overlay::steam_run_callback_update_my_lobby()
{
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    Steam_Friends* steamFriends = get_steam_client()->steam_friends;
    if (std::string(steamFriends->get_friend_rich_presence_silent(settings->get_local_steam_id(), "connect")).length() > 0) {
        i_have_lobby = true;
    } else if (settings->get_lobby().IsValid()) {
        i_have_lobby = true;
    } else {
        i_have_lobby = false;
    }
}

bool Steam_Overlay::is_friend_joinable(std::pair<const Friend, friend_window_state> &f)
{
    PRINT_DEBUG("%" PRIu64 "", f.first.id());
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    Steam_Friends* steamFriends = get_steam_client()->steam_friends;

    if (std::string(steamFriends->get_friend_rich_presence_silent((uint64)f.first.id(), "connect")).length() > 0 ) {
        PRINT_DEBUG("%" PRIu64 " true (connect string)", f.first.id());
        return true;
    }

    FriendGameInfo_t friend_game_info{};
    steamFriends->GetFriendGamePlayed((uint64)f.first.id(), &friend_game_info);
    if (friend_game_info.m_steamIDLobby.IsValid() && (f.second.window_state & window_state_lobby_invite)) {
        PRINT_DEBUG("%" PRIu64 " true (friend in a game)", f.first.id());
        return true;
    }

    PRINT_DEBUG("%" PRIu64 " false", f.first.id());
    return false;
}

void Steam_Overlay::invite_friend(uint64 friend_id, class Steam_Friends* steamFriends, class Steam_Matchmaking* steamMatchmaking)
{
    std::string connect_str = steamFriends->get_friend_rich_presence_silent(settings->get_local_steam_id(), "connect");
    if (connect_str.length() > 0) {
        steamFriends->InviteUserToGame(friend_id, connect_str.c_str());
        PRINT_DEBUG("sent game invitation to friend with id = %llu", friend_id);
    } else {
        // prefer the lobby the game explicitly passed to OpenOverlayInvite(),
        // otherwise fall back to the last joined lobby
        CSteamID lobby_id( invite_lobby_id.load(std::memory_order_relaxed) );
        if (!lobby_id.IsValid()) {
            lobby_id = settings->get_lobby();
        }

        if (lobby_id.IsValid()) {
            steamMatchmaking->InviteUserToLobby(lobby_id, friend_id);
            PRINT_DEBUG("sent lobby invitation (%llu) to friend with id = %llu", lobby_id.ConvertToUint64(), friend_id);
        }
    }
}

void Steam_Overlay::steam_run_callback_friends_actions()
{
    Steam_Friends* steamFriends = get_steam_client()->steam_friends;
    Steam_Matchmaking* steamMatchmaking = get_steam_client()->steam_matchmaking;

    std::for_each(friends.begin(), friends.end(), [this](std::pair<Friend const, friend_window_state> &i) {
        i.second.joinable = is_friend_joinable(i);
    });

    while (!has_friend_action.empty()) {
        auto friend_info = friends.find(has_friend_action.front());
        if (friend_info != friends.end()) {
            uint64 friend_id = (uint64)friend_info->first.id();
            // The user clicked on "Send"
            if (friend_info->second.window_state & window_state_send_message) {
                char* input = friend_info->second.chat_input;
                char* end_input = input + strlen(input);
                char* printable_char = std::find_if(input, end_input, [](char c) { return std::isgraph(c); });

                // Check if the message contains something else than blanks
                if (printable_char != end_input) {
                    // Handle chat send
                    Common_Message msg;
                    Steam_Messages* steam_messages = new Steam_Messages;
                    steam_messages->set_type(Steam_Messages::FRIEND_CHAT);
                    steam_messages->set_message(friend_info->second.chat_input);
                    msg.set_allocated_steam_messages(steam_messages);
                    msg.set_source_id(settings->get_local_steam_id().ConvertToUint64());
                    msg.set_dest_id(friend_id);
                    network->sendTo(&msg, true);

                    friend_info->second.chat_history.append(get_steam_client()->settings_client->get_local_name()).append(": ").append(input).append("\n", 1);
                }
                *input = 0; // Reset the input field

                friend_info->second.window_state &= ~window_state_send_message;
            }
            // The user clicked on "Invite" (but invite all wasn't clicked)
            if (friend_info->second.window_state & window_state_invite) {
                invite_friend(friend_id, steamFriends, steamMatchmaking);

                friend_info->second.window_state &= ~window_state_invite;
            }
            // The user clicked on "Join"
            if (friend_info->second.window_state & window_state_join) {
                std::string connect = steamFriends->get_friend_rich_presence_silent(friend_id, "connect");
                // The user got a lobby invite and accepted it
                if (friend_info->second.window_state & window_state_lobby_invite) {
                    GameLobbyJoinRequested_t data;
                    data.m_steamIDLobby.SetFromUint64(friend_info->second.lobbyId);
                    data.m_steamIDFriend.SetFromUint64(friend_id);
                    callbacks->addCBResult(data.k_iCallback, &data, sizeof(data));

                    friend_info->second.window_state &= ~window_state_lobby_invite;
                } else {
                    // The user got a rich presence invite and accepted it
                    if (friend_info->second.window_state & window_state_rich_invite) {
                        GameRichPresenceJoinRequested_t data = {};
                        data.m_steamIDFriend.SetFromUint64(friend_id);
                        strncpy(data.m_rgchConnect, friend_info->second.connect, k_cchMaxRichPresenceValueLength - 1);
                        callbacks->addCBResult(data.k_iCallback, &data, sizeof(data));

                        friend_info->second.window_state &= ~window_state_rich_invite;
                    } else if (connect.length() > 0) {
                        GameRichPresenceJoinRequested_t data = {};
                        data.m_steamIDFriend.SetFromUint64(friend_id);
                        strncpy(data.m_rgchConnect, connect.c_str(), k_cchMaxRichPresenceValueLength - 1);
                        callbacks->addCBResult(data.k_iCallback, &data, sizeof(data));
                    }

                    //Not sure about this but it fixes sonic racing transformed invites
                    FriendGameInfo_t friend_game_info = {};
                    steamFriends->GetFriendGamePlayed(friend_id, &friend_game_info);
                    uint64 lobby_id = friend_game_info.m_steamIDLobby.ConvertToUint64();
                    if (lobby_id) {
                        GameLobbyJoinRequested_t data;
                        data.m_steamIDLobby.SetFromUint64(lobby_id);
                        data.m_steamIDFriend.SetFromUint64(friend_id);
                        callbacks->addCBResult(data.k_iCallback, &data, sizeof(data));
                    }
                }

                friend_info->second.window_state &= ~window_state_join;
            }
        }
        has_friend_action.pop();
    }

}

void Steam_Overlay::steam_run_callback()
{
    if (!Ready()) return;

    if (overlay_state_changed) {
        overlay_state_changed = false;

        GameOverlayActivated_t data{};
        data.m_bActive = show_overlay;
        data.m_bUserInitiated = true;
        data.m_dwOverlayPID = 123;
        data.m_nAppID = settings->get_local_game_id().AppID();
        callbacks->addCBResult(data.k_iCallback, &data, sizeof(data));
    }

    Steam_Friends* steamFriends = get_steam_client()->steam_friends;
    Steam_Matchmaking* steamMatchmaking = get_steam_client()->steam_matchmaking;

    if (save_settings) {
        save_settings = false;

        const char *language_text = valid_languages[current_language];
        save_global_settings(get_steam_client()->local_storage, username_text, language_text);
        get_steam_client()->settings_client->set_local_name(username_text);
        get_steam_client()->settings_server->set_local_name(username_text);
        get_steam_client()->settings_client->set_language(language_text);
        get_steam_client()->settings_server->set_language(language_text);
        steamFriends->resend_friend_data();
    }

    steam_run_callback_update_my_lobby();

    // if variable == true, then set it to false and return true (because state was changed) in that case
    bool yes_clicked = true;
    if (invite_all_friends_clicked.compare_exchange_weak(yes_clicked, false)) {
        PRINT_DEBUG("Steam_Overlay will send invitations to [%zu] friends if they're using the same app", friends.size());
        uint32 current_appid = settings->get_local_game_id().AppID();
        for (auto &fr : friends) {
            if (fr.first.appid() == current_appid) { // friend is playing the same game
                uint64 friend_id = (uint64)fr.first.id();
                invite_friend(friend_id, steamFriends, steamMatchmaking);
            }
        }
    }

    // don't wait to lock the overlay mutex
    // * the overlay proc might be active and holding the overlay mutex
    // * this steam callback will be blocked, but it has the global mutex locked
    // * the overlay proc tries to lock the global mutex, but since we have it, it will be blocked forever
    if (std::unique_lock lock(overlay_mutex, std::try_to_lock); lock) {
        if (Ready()) {
            // ==============================================================
            // call steam callbacks that has to change the overlay state here
            // ==============================================================

            if (vr_bridge) {
                if (auto config = vr_bridge->ConsumeSaveRequest()) {
                    vr_bridge->SaveResult(save_vr_overlay_settings(local_storage, *config));
                }
            }
            steam_run_callback_friends_actions();
        }

    }
}



// -- steam networking callbacks --
void Steam_Overlay::networking_msg_received(Common_Message *msg)
{
    if (msg->has_steam_messages()) {
        std::lock_guard<std::recursive_mutex> lock(overlay_mutex);

        Friend frd;
        frd.set_id(msg->source_id());
        auto friend_info = friends.find(frd);
        if (friend_info != friends.end()) {
            Steam_Messages const& steam_message = msg->steam_messages();
            // Change color to cyan for friend
            friend_info->second.chat_history.append(friend_info->first.name() + ": " + steam_message.message()).append("\n", 1);
            if (!(friend_info->second.window_state & window_state_show)) {
                friend_info->second.window_state |= window_state_need_attention;
            }

            add_chat_message_notification(friend_info->first.name() + ": " + steam_message.message());
            notify_sound_user_invite(friend_info->second);
        }
    }
}

#endif
