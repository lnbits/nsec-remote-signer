# Settings screen checks

These checks compile the firmware's shared LVGL screen builders on the host,
using its installed LVGL source and the same display/font/memory configuration.
Only the Arduino clock hook is replaced. Previews come from LVGL's real flush
output, not a separately drawn mockup.

From the repository root, after PlatformIO dependencies have been installed:

```sh
cmake -S tests/settings_ui -B .local-validation/settings-ui \
  -DLVGL_SOURCE="$PWD/.pio/libdeps/esp32-s3-n16r8v/lvgl"
cmake --build .local-validation/settings-ui -j 8
ctest --test-dir .local-validation/settings-ui --output-on-failure
```

The layout check writes PPM previews into the build directory's `previews/`.
On macOS, convert one for viewing with:

```sh
sips -s format png .local-validation/settings-ui/previews/device-0.ppm \
  --out .local-validation/settings-ui/previews/device-0.png
```

Checks cover live resizing through all four orientations, device rows fitting
without scrolling, fixed headers during parent-list scrolling, long WiFi status
text, active AP details, password editor controls staying above the keyboard,
keyboard Done/Cancel not invoking Save, and the firmware save/rollback handlers.
Client detail checks cover field focus, numeric/comma entry, keyboard reuse,
disabled automatic-kind fields, and fixed actions. Device Information previews
include wrapped relay URLs and full public keys. Pressed-row previews check that
text containers stay transparent. Storage checks compile the actual
`device_settings.cpp` against an in-memory Preferences substitute, covering
legacy defaults/keys, reloads, independent writes and open/write failures.
These do not replace physical touch/display checks or a hardware restart test.
