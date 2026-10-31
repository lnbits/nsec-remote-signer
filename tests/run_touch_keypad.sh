#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
cxx=${CXX:-c++}
"$cxx" -std=c++11 -Wall -Wextra -fsanitize=address,undefined -Itests/touch_stubs -Isrc tests/touch_input.cpp src/AXS15231B_touch.cpp -o "$test_dir/touch"
"$test_dir/touch"
python3 - "$test_dir" <<'PY'
import concurrent.futures,pathlib,subprocess,sys
root=pathlib.Path('.pio/libdeps/esp32-s3-n16r8v/lvgl');out=pathlib.Path(sys.argv[1]);sources=sorted((root/'src').rglob('*.c'))
flags=['-DLV_CONF_SKIP','-DLV_MEM_SIZE=131072','-DLV_INDEV_DEF_READ_PERIOD=1','-DLV_USE_LOG=0']
def build(item):
 i,p=item;obj=out/(str(i)+'.o');subprocess.run(['cc','-std=c99','-O1','-w',*flags,'-c',str(p),'-o',str(obj)],check=True);return str(obj)
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:objects=list(pool.map(build,enumerate(sources)))
subprocess.run(['ar','rcs',str(out/'lvgl.a'),*objects],check=True)
PY
"$cxx" -std=c++11 -DLV_CONF_SKIP -DLV_MEM_SIZE=131072 -DLV_INDEV_DEF_READ_PERIOD=1 -DLV_USE_LOG=0 -Itests/touch_stubs -Isrc -I.pio/libdeps/esp32-s3-n16r8v/lvgl tests/pin_keypad.cpp src/AXS15231B_touch.cpp "$test_dir/lvgl.a" -o "$test_dir/keypad"
"$test_dir/keypad"
