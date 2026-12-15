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

For an end-to-end check with SteamVR, start the game both with and without
a connected headset. Unlock two achievements together, try both mirror
settings, and disconnect the selected controller. Open Toast Setup, change
the anchor, flip the image and save. Close SteamVR's dashboard while a
preview is visible. Verify the preview disappears, then restart the game
and check that the saved values and the account name and language are intact.
