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
