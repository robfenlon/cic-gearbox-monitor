#!/usr/bin/env bash
# Builds Gearbox Monitor in WSL or Linux: host tests, screen previews, then app.so for the CIC and its package.
# Usage: scripts/build.sh [extracted CFW SDK]   (default: $CFW_SDK, then /mnt/c/dev/tools/cfw-sdk-0.12.0)
# It never deploys: the result is app/dist/gearbox-monitor.zip and app/dist/receipt.json.
set -euo pipefail
cd "$(dirname "$0")/.."
sdk="${1:-${CFW_SDK:-/mnt/c/dev/tools/cfw-sdk-0.12.0}}"

need() { command -v "$1" >/dev/null || { echo "missing $1: sudo apt install $2" >&2; exit 1; }; }
need python3 python3
need gcc gcc
need sh4-linux-gnu-gcc gcc-sh4-linux-gnu
[ -f "$sdk/cfw.py" ] || { echo "no CFW SDK at $sdk" >&2; exit 1; }

flags=(-std=gnu99 -Wall -Wextra -Werror -I"$sdk/include" -DLV_CONF_INCLUDE_SIMPLE -Iapp)

echo "== licence files in the package"
cmp LICENSE.md app/assets/LICENSE.md
cmp NOTICE.md app/assets/NOTICE.md

echo "== host tests"
logic=(app/gearbox.c app/match.c app/scan.c)
gcc "${flags[@]}" -o tests/test_scan.out tests/test_scan.c app/match.c app/scan.c
./tests/test_scan.out
gcc "${flags[@]}" -o tests/test_gearbox.out tests/test_gearbox.c "${logic[@]}"
./tests/test_gearbox.out
gcc "${flags[@]}" -o tests/test_reader.out tests/test_reader.c "${logic[@]}"
./tests/test_reader.out

echo "== screen previews (host LVGL)"
mkdir -p tests/preview docs
rm -f tests/preview/*.ppm tests/preview/*.png
gcc "${flags[@]}" -o tests/preview.out tests/preview.c app/view.c "${logic[@]}" \
    "$sdk/lib/linux/libcicfw-lvgl8.so.1" -Wl,-rpath,"$sdk/lib/linux"
./tests/preview.out 800 480 tests/preview
./tests/preview.out 1280 480 tests/preview
python3 scripts/ppm2png.py tests/preview/*.ppm
cp tests/preview/driving-800x480.png docs/preview-800x480.png
cp tests/preview/driving-1280x480.png docs/preview-1280x480.png
cp tests/preview/raw-800x480.png docs/preview-raw-800x480.png
cp tests/preview/sources-800x480.png docs/preview-sources-800x480.png
echo "previews in tests/preview/"

echo "== SH4 warnings"  # cfw.py shows compiler output only when the build fails
sh4-linux-gnu-gcc -m4 -ml -std=gnu99 -Os -fPIC -ffreestanding -Wall -Wextra -Werror -nostdinc \
    -isystem "$sdk/include-app/libc" -isystem "$(sh4-linux-gnu-gcc -print-file-name=include)" \
    -I"$sdk/include" -DLV_CONF_INCLUDE_SIMPLE -Iapp -fsyntax-only app/*.c

echo "== SH4 build and package"
python3 "$sdk/cfw.py" check --project app --target sh4
python3 "$sdk/cfw.py" build --project app --target sh4
python3 "$sdk/cfw.py" package --project app
sha256sum app/dist/gearbox-monitor.zip
