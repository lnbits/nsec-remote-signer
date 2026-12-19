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
text, the active AP screen, password editor controls staying above the keyboard,
keyboard Done/Cancel not invoking Save, and the firmware save/rollback handlers.
The `ap-qr-*.ppm` previews use synthetic WiFi credentials in both orientations.
Checks cover QR field escaping, the white border, manual entry details, Back
and Exit AP Mode, including 63-character passwords.
Client detail checks cover editable names and text/numeric keyboard switching,
first-connection dates, field focus, numeric/comma entry, keyboard reuse,
disabled automatic-kind fields, and fixed actions. Device Information previews
include wrapped relay URLs and full public keys. Pressed-row previews check that
text containers stay transparent. Storage checks compile the actual
`device_settings.cpp` against an in-memory Preferences substitute, covering
legacy defaults/keys, reloads, independent writes and open/write failures.
The WiFi password checks cover the Show password checkbox with the keyboard
open, cursor and text preservation, and masking again on both submit paths.
Run `tests/run_touch_keypad.sh` for held keys, slides, rapid taps and keyboard
layout changes with the touch driver and LVGL.

The wider settings review also covers the WiFi network list/password form,
first-use PIN setup, change-PIN form and PIN verification gates in both orientations. Checks verify
masked digit-only fields, one-digit-per-touch keypad flags, field focus, fixed
actions, and PIN overlays coexisting with the parent menu. Client pagination is
checked through all 30 clients within the firmware's 32 KB LVGL pool, including
empty lists and page clamping after removal. Storage tests cover replacing the
old factory PIN and hotspot password, retaining custom values across restarts,
and ensuring failed writes do not activate new credentials.

These checks do not replace physical touch/display checks, real WiFi connection
attempts, or a hardware restart test.
