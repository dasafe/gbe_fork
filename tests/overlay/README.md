# Overlay regression tests

From the repository root, with a C++17 compiler and threads available, run

```sh
mkdir -p build/overlay-tests
c++ -std=c++17 -pthread -DEMU_OVERLAY -Idll -Ilibs -Ioverlay_experimental \
    tests/overlay/overlay_tests.cpp overlay_experimental/overlay/vr_overlay.cpp \
    overlay_experimental/overlay/vr_toast_image.cpp -o build/overlay-tests/overlay_tests
(cd build/overlay-tests && ./overlay_tests)
```

Keep assertions enabled. The test executable supplies its own OpenVR runtime,
so omit `dll/vr_runtime.cpp` from this test target. No headset or SteamVR is
needed. The test writes companion snapshots under `overlay-test-output` in
its working directory.

The simulated runtime checks both wrist roles, loss and recovery of tracking,
angular width limits, opacity and shimmer, and the dashboard's flipped input
coordinates. The image tests cover fractional glyph coverage, adaptive height,
PNG dimensions, localized labels and pagination. The navigation tests exercise
history, real achievement previews and changes to the saved settings.

## Data, time and screenshot tests

Run each test program in a writable, disposable directory. Keep assertions enabled.
Use the same C++17 and thread flags as above. Add `-Ihelpers` for the shared
file helpers and link `user32` on Windows. The screenshot tests use synthetic
pixels and a simulated renderer. They do not capture the desktop or access the
system clipboard.

| Test under `tests/overlay/` | Additional sources | What it checks |
| --- | --- | --- |
| `storage_tests.cpp` | `dll/local_storage.cpp` and `helpers/common_helpers.cpp` | Atomic replacements, locked files, JSON serialization failures and temporary files |
| `backup_tests.cpp` | `dll/save_backup.cpp` | Session triggers, write batches, progress changes, legacy snapshots, manual copies, retention and failures |
| `percentage_tests.cpp` | None | Validation, ordering, rarity boundaries, preserving unrelated JSON and refusing stale writes |
| `playtime_tests.cpp` | `dll/playtime.cpp` | Focus transitions, long sessions, periodic checkpoints and preservation of old or invalid files |
| `screenshot_tests.cpp` | `dll/screenshot_library.cpp` and `dll/screenshot_format.cpp` | Pixel layouts, HDR, row stride, queue priority, crop size and colliding filenames |
| `gallery_tests.cpp` | `dll/screenshot_library.cpp` and `overlay_experimental/overlay/screenshot_gallery.cpp` | Pointer-centered zoom, pan limits, delayed textures, shared previews, sorting, favorites, pin restoration and confirmed deletion |
| `screenshot_api_tests.cpp` | `dll/screenshot_library.cpp` and `dll/steam_screenshots.cpp` | Hook routing, callbacks, lifetime of imported files, VR pairs and metadata |

The storage test uses the same release headers and generated protocol headers as
the API test. On Windows also link shell32 and shlwapi. Its small filesystem
adapters replace the emulator's global path helpers for this test only.

The format and gallery tests require `EMU_OVERLAY` and the include directory
containing `InGameOverlay/RendererHook.h`. For the API test use the emulator's
release includes, generated protocol headers and `EMU_RELEASE_BUILD`. The test
supplies its own storage and callback adapters. Leave the regular implementations
of those adapters out of its link step.

## Desktop overlay checks

* Set the general background alpha below 1. The screenshot gallery and preview
  should be as opaque as the achievements window.
* Open landscape and portrait images. Hold Ctrl and turn the wheel over a
  detail. It should stay under the pointer until the view reaches an edge.
  Drag to pan, then use **Fit** and check that changing pictures resets zoom.
* Choose **Crop** and drag the first selection in both directions. Move it
  against an edge and adjust the handles. The window should stay still.
  Zoom again and check the same source area remains selected.
* **Save crop** should create a separate gallery entry and leave the original
  intact. **Pin crop** should display the selection without saving another
  file. Try editing and cancelling a second crop on that pin.
* Adjust pin opacity, then close and reopen the overlay. During gameplay,
  only the selected pixels should be visible, with no background or border.
  Check small and tall crops for movement or gradual resizing.
* With notification title bolding disabled, check long titles, hidden titles
  and percentages in the achievement list at different window widths.
* Automatic backups should remain silent. A successful manual backup should
  display a confirmation for three seconds. Empty and failed attempts should
  leave no confirmation.

## SteamVR checks

For an end-to-end check with SteamVR, start the game both with and without
a connected headset. Unlock two achievements together, try both mirror
settings, and disconnect the selected controller. Open Toast Setup, change
the anchor, flip the image and save. Close SteamVR's dashboard while a
preview is visible. Verify the preview disappears, then restart the game
and check that the saved values and the account name and language are intact.

* In **Settings**, use the upper right selector to cycle through normal, rare,
  progress, long text and in-game samples. **Test achievement** plays the
  configured animation. Panel-only mode shows a static sample inside the tab.
  Tests should never change the game's achievements, play an unlock sound or
  appear in history.
* Compare the two text sliders at 0.75x and 1.50x, with and without a custom
  font. Check accented letters, multiple scripts, long descriptions and the
  progress bar. Select a row to read text that exceeds the toast's height.
* Compare smoothing at 0, 45 and 150 ms. Turn the controller, lose tracking,
  then recover. With constant angle enabled, width should follow distance
  relative to 50 cm within the 8–30 cm width range. The countdown runs even
  if the wrist is out of sight.
* Unlock several achievements in a row. Check that the **History** tab shows
  the last 20 achievement notifications of this session, newest first. Check
  unlock dates, rare borders, icons, locked progress and hidden descriptions.
