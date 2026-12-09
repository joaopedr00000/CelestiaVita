#!/usr/bin/env bash
set -euo pipefail
vpk="$(realpath "$1")"
report="$(realpath -m "$2")"
mkdir -p "$report"
work="$(mktemp -d)"
export HOME="$work/home" XDG_DATA_HOME="$work/data" XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache"
mkdir -p "$HOME" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME"
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe SDL_AUDIODRIVER=dummy QT_QPA_PLATFORM=xcb
pid=""
cleanup() {
  if [[ -n "$pid" ]]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
  find "$work" -type f \( -iname 'Vita3K.log' -o -name port.log \) -exec cp {} "$report/" \; || true
  rm -rf "$work"
}
trap cleanup EXIT
# Official nightly build 4550, 2026-12-09, commit f58ed33.
# The continuous tag is mutable: fail closed if the official asset changes.
echo 'Vita3K build 4550, commit f58ed33' > "$report/emulator-build.txt"
echo 'Downloading official AppImage' | tee -a "$report/setup.log"
curl -fL --retry 3 --max-time 180 https://github.com/Vita3K/Vita3K/releases/download/continuous/Vita3K-x86_64.AppImage -o "$work/Vita3K.AppImage" 2>>"$report/setup.log" || { cat "$report/setup.log"; exit 1; }
echo "c008a18191f6c3735e33bae73e77248237c5e3c53683de4a8857de57b586a0d8  $work/Vita3K.AppImage" | sha256sum -c -
chmod +x "$work/Vita3K.AppImage"
cd "$work"
./Vita3K.AppImage --appimage-extract > "$report/extract.log"
emu="$work/squashfs-root/AppRun"
"$emu" --version | tee "$report/version.txt"
"$emu" --help > "$report/help.txt"
grep -q -- '--frontend' "$report/help.txt"
glxinfo -B > "$report/glxinfo.txt"
# Only official Sony distribution; never archive or redistribute firmware.
curl -fL --retry 2 --max-time 120 'https://dmx01.psv.update.playstation.net/update/psv/image/2022_0209/rel_f2c7b12fe85496ec88a0391b514d6e3b/PSVUPDAT.PUP' -o "$work/firmware.pup"
timeout 120 "$emu" --firmware "$work/firmware.pup" > "$report/firmware-install.log" 2>&1 || { cat "$report/firmware-install.log"; exit 1; }
# Vita3K accepts a content path for install+run. Install the exact VPK being tested.
"$emu" --frontend sdl --backend-renderer OpenGL "$vpk" > "$report/emulator-stdout.log" 2>&1 &
pid=$!
log=""
for i in $(seq 1 180); do
  kill -0 "$pid" 2>/dev/null || { echo 'FAIL: emulator exited before first frame'; exit 1; }
  log="$(find "$work" -name port.log -print -quit)"
  if [[ -n "$log" ]] && grep -Eq 'first frame OK' "$log"; then break; fi
  sleep 1
done
[[ -n "$log" ]] && grep -q 'first frame OK' "$log" || { echo 'FAIL: no native first-frame marker'; exit 1; }
import -window root "$report/first-frame.png"
# Keep the exact same session alive, without treating emulator liveness alone as success.
for i in $(seq 1 30); do kill -0 "$pid" 2>/dev/null || { echo 'FAIL: emulator exited during soak'; exit 1; }; sleep 1; done
import -window root "$report/after-soak.png"
cp "$log" "$report/port.log"
printf 'PASS: native first-frame marker and 30-second process survival\nNOT TESTED: input, navigation, visual correctness, physical Vita stability\n' | tee "$report/result.txt"
