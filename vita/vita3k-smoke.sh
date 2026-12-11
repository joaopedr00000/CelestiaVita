#!/usr/bin/env bash
set -Eeuo pipefail
trap 'printf "FAIL: smoke test line %s (exit %s)\n" "$LINENO" "$?" >&2' ERR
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
  find "$work" -type f \( -iname 'Vita3K.log' -o -name port.log -o -name port-prev.log -o -name 'B22-*.log' \) -exec cp {} "$report/" \; || true
  rm -rf "$work"
}
trap cleanup EXIT
# The continuous tag rotates. Use the digest published by GitHub for the
# exact official release asset, and record its build/commit for reproducibility.
# Retry on a rotation between metadata lookup and download; never skip hashing.
verified=0
for attempt in 1 2 3; do
  echo "Resolving official Vita3K release (attempt $attempt)" | tee -a "$report/setup.log"
  auth=()
  if [[ -n "${GITHUB_TOKEN:-}" ]]; then auth=(-H "Authorization: Bearer $GITHUB_TOKEN"); fi
  if ! curl -fsSL --retry 2 --max-time 60 "${auth[@]}" -H 'Accept: application/vnd.github+json' 'https://api.github.com/repos/Vita3K/Vita3K/releases/tags/continuous' -o "$report/vita3k-release.json"; then continue; fi
  if ! python3 - "$report/vita3k-release.json" > "$report/vita3k-asset.txt" <<'PY'
import json, re, sys
r=json.load(open(sys.argv[1]))
assert r["tag_name"]=="continuous" and not r["draft"]
a=next(a for a in r["assets"] if a["name"]=="Vita3K-x86_64.AppImage")
assert a["state"]=="uploaded"
assert re.fullmatch(r"sha256:[0-9a-f]{64}", a["digest"])
assert a["browser_download_url"]=="https://github.com/Vita3K/Vita3K/releases/download/continuous/Vita3K-x86_64.AppImage"
assert int(a["size"])>1000000
print(a["digest"].split(":")[1])
print(a["browser_download_url"])
print(a["size"])
PY
  then continue; fi
  mapfile -t meta < "$report/vita3k-asset.txt"
  rm -f "$work/Vita3K.AppImage"
  if curl -fL --retry 2 --max-time 180 "${meta[1]}" -o "$work/Vita3K.AppImage" 2>>"$report/setup.log" &&
     [[ "$(stat -c %s "$work/Vita3K.AppImage")" == "${meta[2]}" ]] &&
     echo "${meta[0]}  $work/Vita3K.AppImage" | sha256sum -c - | tee -a "$report/setup.log"; then
    verified=1
    break
  fi
  echo 'Release download or digest mismatch; resolving metadata again' | tee -a "$report/setup.log"
done
[[ "$verified" == 1 ]] || { echo 'FAIL: unable to verify official Vita3K asset'; exit 1; }
python3 - "$report/vita3k-release.json" > "$report/emulator-build.txt" <<'PY'
import json, sys
r=json.load(open(sys.argv[1]))
a=next(a for a in r["assets"] if a["name"]=="Vita3K-x86_64.AppImage")
print(r.get("body",""))
print("asset_id:",a["id"])
print("digest:",a["digest"])
PY
cat "$report/emulator-build.txt"
chmod +x "$work/Vita3K.AppImage"
cd "$work"
./Vita3K.AppImage --appimage-extract > "$report/extract.log"
emu="$work/squashfs-root/AppRun"
"$emu" --version | tee "$report/version.txt"
"$emu" --help > "$report/help.txt"
grep -q -- '--frontend' "$report/help.txt"
glxinfo -B > "$report/glxinfo.txt"
# Use Mesa's Vulkan CPU driver, avoiding AppImage/host GLX ABI conflicts.
icd="$(find /usr/share/vulkan/icd.d -name 'lvp_icd*.json' -print -quit)"
test -n "$icd"
export VK_DRIVER_FILES="$icd" VK_ICD_FILENAMES="$icd"
vulkaninfo --summary > "$report/vulkaninfo.txt" 2>&1
# Use Sony's published update hosts; legacy HTTP is acceptable only with
# a pinned SHA-256 for the complete public firmware file. No TLS bypass.
get_firmware() {
  local target="$1" digest="$2"; shift 2
  local url
  for url in "$@"; do
    echo "Trying official firmware URL: $url" | tee -a "$report/setup.log"
    if curl -fL --retry 1 --connect-timeout 10 --max-time 100 "$url" -o "$target" 2>>"$report/setup.log" &&
       echo "$digest  $target" | sha256sum -c -; then return 0; fi
    rm -f "$target"
  done
  cat "$report/setup.log"
  return 1
}
get_firmware "$work/firmware.pup" 6ef6dc8da6db026f28647713e473486d770087a605c52a8d751bfca7478386cf \
  'https://dmx01.psv.update.playstation.net/update/psv/image/2022_0209/rel_f2c7b12fe85496ec88a0391b514d6e3b/PSVUPDAT.PUP' \
  'http://dmx01.psv.update.playstation.net/update/psv/image/2022_0209/rel_f2c7b12fe85496ec88a0391b514d6e3b/PSVUPDAT.PUP'
get_firmware "$work/fonts.pup" c3c03fc7363dd573d90e5157629bf11551f434b283cc898d9ffc71dd716b791c \
  'http://dus01.psp2.update.playstation.net/update/psp2/image/2022_0209/sd_59dcf059d3328fb67be7e51f8aa33418/PSP2UPDAT.PUP'
timeout 120 "$emu" --firmware "$work/firmware.pup" > "$report/firmware-install.log" 2>&1 || { cat "$report/firmware-install.log"; exit 1; }
timeout 120 "$emu" --firmware "$work/fonts.pup" > "$report/font-install.log" 2>&1 || { cat "$report/font-install.log"; exit 1; }
# Installation CLI may exit 0 on errors. Verify actual installed contents.
test -n "$(find "$work" -type f -path '*/vs0/*' -print -quit)"
test -n "$(find "$work" -type f -path '*/sa0/*' -print -quit)"
# Run CPU-only regression in the actual ARM app before requiring the
# separately installed PSM shader compiler. No graphics claims from this.
lab=0
vs="$(find "$work" -type d -name vs0 -print -quit)"
test -n "$vs"
vitafs="$(dirname "$vs")"
native_dir="$vitafs/ux0/data/CelestiaVita"
mkdir -p "$native_dir"
if [[ "$(basename "$vpk")" == *0.3-test* || "$(basename "$vpk")" == *0.[456789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
  lab=1
  touch "$native_dir/lab.cpu"
  "$emu" --frontend sdl --backend-renderer Vulkan "$vpk" > "$report/cpu-emulator.log" 2>&1 &
  pid=$!
  for i in $(seq 1 240); do
    if [[ -f "$native_dir/port.log" ]] && grep -q "CPU LAB PASS all journeys" "$native_dir/port.log"; then break; fi
    if ! kill -0 "$pid" 2>/dev/null; then break; fi
    sleep 1
  done
  if [[ -f "$native_dir/port.log" ]]; then
    cp "$native_dir/port.log" "$report/cpu-port.log"
    cat "$report/cpu-port.log"
  else
    tail -n 80 "$report/cpu-emulator.log"
    echo "FAIL: CPU mode never reached native log"; exit 1
  fi
  grep -q 'CPU LAB PASS all journeys' "$report/cpu-port.log"
  test "$(grep -c "LAB PASS catalog" "$report/cpu-port.log")" -eq 12
  grep -q 'LAB PASS time controls' "$report/cpu-port.log"
  grep -q 'LAB PASS Moon' "$report/cpu-port.log"
  if [[ "$(basename "$vpk")" == *0.[456789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    grep -q "LAB PASS packaged stellar catalog count" "$report/cpu-port.log"
    test "$(grep -c "^LAB PASS object " "$report/cpu-port.log")" -eq 8
  fi
  ! grep -q 'LAB FAIL' "$report/cpu-port.log"
  kill "$pid" 2>/dev/null || true
  wait "$pid" 2>/dev/null || true
  pid=""
  rm -f "$native_dir/lab.cpu" "$native_dir/port.log"
  echo 'PASS: native ARM simulation without graphics' | tee "$report/cpu-result.txt"
fi
# Prefer an operator-provided PSM module. In hosted CI use the publicly
# documented extracted PSM compiler, verified against its published digest.
# Never publish the module or include it in VPKs or diagnostic artifacts.
if [[ -n "${VITA_SHADER_COMPILER:-}" ]]; then
  test -s "$VITA_SHADER_COMPILER"
  mkdir -p "$vitafs/ur0/data"
  cp "$VITA_SHADER_COMPILER" "$vitafs/ur0/data/libshacccg.suprx"
fi
if [[ ! -s "$vitafs/ur0/data/libshacccg.suprx" && ! -s "$vitafs/ur0/data/external/libshacccg.suprx" ]]; then
  mkdir -p "$vitafs/ur0/data"
  module="$vitafs/ur0/data/libshacccg.suprx"
  curl -fsSL --retry 2 --max-time 90 'https://raw.githubusercontent.com/AnimMouse/SceShaccCg/main/libshacccg.suprx' -o "$module"
  echo "188adb8c34c3983d63244c32d981fd7b518a8dcfd200f5886233fface6b5fa40  $module" | sha256sum -c -
  test "$(stat -c %s "$module")" -eq 3407920
  echo 'Verified PSM runtime compiler for disposable emulator only' | tee -a "$report/setup.log"
fi
# The test-mode camera/script flow differs from normal startup. Exercise
# the installed app with NO markers, before starting graphical regression.
if [[ "$lab" == 1 ]]; then
  rm -f "$native_dir/lab.enable" "$native_dir/lab.cpu" "$native_dir/cache.enable" "$native_dir/port.log"
  test -s "$vitafs/ux0/app/CELV00001/eboot.bin"
  for boot in 1 2; do
    rm -f "$native_dir/port.log"
    if [[ "$(basename "$vpk")" == *0.22-test* ]]; then
      printf "OLD B18 sentinel boot %s\n" "$boot" > "$native_dir/port.log"
    fi
    "$emu" --frontend sdl --backend-renderer Vulkan --installed-path CELV00001 > "$report/normal-boot-$boot-emulator.log" 2>&1 &
    pid=$!
    for i in $(seq 1 180); do
      kill -0 "$pid" 2>/dev/null || break
      if [[ -f "$native_dir/port.log" ]] && grep -q 'first frame OK' "$native_dir/port.log" && grep -q '^HEARTBEAT' "$native_dir/port.log"; then break; fi
      sleep 1
    done
    if [[ -f "$native_dir/port.log" ]]; then
      cp "$native_dir/port.log" "$report/normal-boot-$boot-port.log"
      cat "$native_dir/port.log"
    fi
    if ! kill -0 "$pid" 2>/dev/null || ! grep -q 'first frame OK' "$native_dir/port.log" || ! grep -q '^HEARTBEAT' "$native_dir/port.log"; then
      tail -n 80 "$report/normal-boot-$boot-emulator.log"
      echo "FAIL: normal installed-app boot $boot"; exit 1
    fi
    if [[ "$(basename "$vpk")" == *0.[56789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      grep -Eq 'B(0[56789]|[12][0-9]): loading screen ready' "$native_dir/port.log"
      grep -Eq 'B(0[56789]|[12][0-9]): simulation worker joined' "$native_dir/port.log"
      grep -Eq 'B(0[56789]|[12][0-9]): loading resources released' "$native_dir/port.log"
      ! grep -Eq 'B(0[56789]|[12][0-9]): loading artwork unavailable' "$native_dir/port.log"
      grep -Eq 'B(0[56789]|[12][0-9]): loading frame dots=' "$native_dir/port.log"
    fi
    before="$(grep -c '^HEARTBEAT' "$native_dir/port.log")"
    sleep 30
    kill -0 "$pid" 2>/dev/null
    after="$(grep -c '^HEARTBEAT' "$native_dir/port.log")"
    [[ "$after" -gt "$before" ]]
    ! grep -Eq 'LAB FAIL|FATAL:|std::bad_alloc|unknown C\+\+ exception' "$native_dir/port.log"
    if [[ "$(basename "$vpk")" == *0.[6789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      grep -q 'CPUPOOL ready workers=' "$native_dir/port.log"
      grep -q 'CPUPOOL serial comparison PASS' "$native_dir/port.log"
      grep -q '^PERF frames=' "$native_dir/port.log"
      grep -q '^MEMORY frame=' "$native_dir/port.log"
      if [[ "$(basename "$vpk")" == *0.[789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
        grep -q '^PACER target_fps=30 budget_us=33334' "$native_dir/port.log"
        grep -q '^PACER frames=' "$native_dir/port.log"
        awk '/^PERF frames=/ {for(i=1;i<=NF;i++) if($i ~ /^fps=/){split($i,a,"="); if(a[2]+0>30.05)bad=1; n++}} END{exit (bad || !n)}' "$native_dir/port.log"
      fi
      grep -q '^CPUPOOL batches=' "$native_dir/port.log"
      ! grep -q 'CPUPOOL serial comparison FAIL' "$native_dir/port.log"
    fi
    import -window root "$report/normal-boot-$boot.png"
    if [[ "$(basename "$vpk")" == *0.22-test* ]]; then
      grep -q '^LOG_SESSION build=B22 file=' "$native_dir/port.log"
      grep -q '^=== Celestia Vita B22 startup ===' "$native_dir/port.log"
      grep -q "^LOG_REVISION ${GITHUB_SHA:-local}$" "$native_dir/port.log"
      session_path="$(sed -n 's/^LOG_SESSION build=B22 file=ux0:data\/CelestiaVita\/\([^ ]*\) .*/\1/p' "$native_dir/port.log" | head -1)"
      [[ "$session_path" == B22-*.log && -s "$native_dir/$session_path" ]]
      # Do not freeze the emulator halfway through writing the two sinks.
      matched=0
      for attempt in $(seq 1 20); do
        cp "$native_dir/port.log" "$report/normal-boot-$boot-mirror.log"
        cp "$native_dir/$session_path" "$report/normal-boot-$boot-session.log"
        if cmp -s "$report/normal-boot-$boot-mirror.log" "$report/normal-boot-$boot-session.log"; then matched=1; break; fi
        sleep 0.2
      done
      [[ "$matched" == 1 ]] || { echo "FAIL: session log and mirror differ"; exit 1; }
      grep -q "^OLD B18 sentinel boot $boot$" "$native_dir/port-prev.log"
      ! grep -q "OLD B18 sentinel" "$report/normal-boot-$boot-session.log"
      echo "$session_path" > "$report/normal-boot-$boot-session-name.txt"
      if [[ "$boot" == 2 ]]; then
        ! cmp -s "$report/normal-boot-1-session-name.txt" "$report/normal-boot-2-session-name.txt"
      fi
      echo "PASS: stale log rotated, fresh unique B22 session and matching mirror"
    fi
    cp "$native_dir/port.log" "$report/normal-boot-$boot-port.log"
    kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    pid=""
    echo "PASS: ordinary installed-app boot $boot and sustained frames"
  done
  rm -f "$native_dir/port.log"
  touch "$native_dir/lab.enable"
fi

# Vita3K accepts a content path for install+run. Install the exact VPK being tested.
"$emu" --frontend sdl --backend-renderer Vulkan "$vpk" > "$report/emulator-stdout.log" 2>&1 &
pid=$!
log=""
for i in $(seq 1 240); do
  kill -0 "$pid" 2>/dev/null || { echo 'FAIL: emulator exited before first frame'; tail -n 70 "$report/emulator-stdout.log"; exit 1; }
  log="$(find "$work" -name port.log -print -quit)"
  if [[ -n "$log" ]] && grep -Eq 'first frame OK' "$log"; then break; fi
  sleep 1
done
[[ -n "$log" ]] && grep -q 'first frame OK' "$log" || { echo 'FAIL: no native first-frame marker'; tail -n 70 "$report/emulator-stdout.log"; if [[ -n "$log" ]]; then cat "$log"; fi; exit 1; }
import -window root "$report/first-frame.png"
if [[ "$lab" == 1 ]]; then
  for i in $(seq 1 420); do
    kill -0 "$pid" 2>/dev/null || { cat "$log"; exit 1; }
    if grep -q "LAB FAIL" "$log"; then cat "$log"; exit 1; fi
    if grep -q "LAB PASS all planet journeys" "$log"; then break; fi
    sleep 1
  done
  grep -q "LAB PASS all planet journeys" "$log"
  test "$(grep -c "LAB PASS catalog" "$log")" -eq 12
  if [[ "$(basename "$vpk")" == *0.[456789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    expected_journeys=22
    if [[ "$(basename "$vpk")" == *0.22-test* ]]; then
      expected_journeys=24
      # B22 adds Hubble to the eleven previous targets, two visits each.
      for target in Mercury Venus Earth Mars Jupiter Saturn Uranus Neptune Pluto Earth/ISS Earth/Hubble Neptune/Larissa; do
        count="$(grep -Fc "LAB navigation Sol/$target distance_km=" "$log" || true)"
        [[ "$count" == 2 ]] || { echo "FAIL: Sol/$target expected two visits, got $count"; cat "$log"; exit 1; }
      done
    fi
    actual_journeys="$(grep -c "^LAB PASS navigation$" "$log" || true)"
    [[ "$actual_journeys" -eq "$expected_journeys" ]] || { echo "FAIL: expected $expected_journeys successful journeys, got $actual_journeys"; cat "$log"; exit 1; }
    echo "PASS: $actual_journeys expected navigation journeys"
    grep -Eq "CACHE reclaimed=[1-9][0-9]*" "$log"
  else
    test "$(grep -c "^LAB PASS navigation$" "$log")" -eq 9
  fi
  grep -q "LAB PASS Moon" "$log"
  grep -Eq '^GRAPHICS_FLAGS .*comet_tails=1' "$log"
  grep -q '^PRELOAD complete handles=' "$log"
  grep -q '^CPUPOOL_WAIT ' "$log"
  grep -q '^TEXTURE_TIMING ' "$log"
  grep -q '^RENDER_STAGE ' "$log"
  if [[ "$(basename "$vpk")" == *0.19-test* || "$(basename "$vpk")" == *0.22-test* ]]; then
    grep -q '^CPUPOOL_WAKE ' "$log"
    grep -q '^CPUPOOL_ADAPT ' "$log"
    grep -Eq '^MODEL_(GROUP_)?BATCH ' "$log"
    grep -q '^HUBBLE_MODEL offline' "$log"
    grep -q '^HUBBLE_GEOMETRY vertices=22177 primitives=23959 materials=20' "$log"
    grep -q '^HUBBLE_GROUPS count=20$' "$log"
    grep -q '^HUBBLE_DRAW_STATS ' "$log"
    grep -q '^PERF_TAIL ' "$log"
    grep -q '^MODEL_STATS ' "$log"
    ! grep -q '^MODEL_DRAW ' "$log"
    grep -q '^LAB MENU snapshot ' "$log"
    if [[ "$(basename "$vpk")" == *0.22-test* ]]; then grep -q '^LAB PASS current session log viewer' "$log"; fi
    ! grep -Eq 'TEXTURE missing_or_invalid textures/lores/(isspanel|isssolar|issrad)\\.jpg' "$log"
  fi
  grep -q "^LAB navigation Sol/Earth/ISS " "$log"
  grep -q "^LAB navigation Sol/Earth/Hubble " "$log"
  grep -q "^LAB navigation Sol/Neptune/Larissa " "$log"
  if [[ "$(basename "$vpk")" == *0.[456789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    grep -q "LAB PASS packaged stellar catalog count" "$log"
    test "$(grep -c "^LAB PASS object " "$log")" -eq 8
  fi
  if [[ "$(basename "$vpk")" == *0.[89]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    grep -q "LAB PASS pause menu state" "$log"
    grep -q "LAB PASS right stick zoom" "$log"
    grep -q "^STAR_GLOW BuildGaussianGlareTexture RGBA8 no_mips" "$log"
    if [[ "$(basename "$vpk")" == *0.9-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      grep -q "^NEON validation PASS" "$log"
      grep -q "^NEON bench " "$log"
    fi
  fi
  grep -q "LAB PASS time controls" "$log"
  import -window root "$report/last-planet.png"
  if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    names=(milky-way andromeda m13 m44 m45 return-earth)
    for idx in 0 1 2 3 4 5; do
      ready=0
      for i in $(seq 1 180); do
        kill -0 "$pid" 2>/dev/null || { cat "$log"; exit 1; }
        if grep -Eq 'LAB FAIL|FATAL:|GL_ERROR|std::bad_alloc|unknown C\+\+ exception' "$log"; then cat "$log"; exit 1; fi
        if grep -q "^LAB DSO READY index=$idx " "$log"; then
          if grep -q "^LAB PASS DSO index=$idx " "$log"; then echo "FAIL: missed screenshot for $idx"; exit 1; fi
          import -window root "$report/dso-${names[$idx]}.png"
          ready=1; break
        fi
        sleep 1
      done
      [[ "$ready" == 1 ]] || { cat "$log"; echo "FAIL: DSO scene $idx never arrived"; exit 1; }
    done
    for i in $(seq 1 180); do
      kill -0 "$pid" 2>/dev/null || { cat "$log"; exit 1; }
      if grep -q 'LAB FAIL' "$log"; then cat "$log"; exit 1; fi
      if grep -q 'LAB PASS all deep sky journeys and return Earth' "$log"; then break; fi
      sleep 1
    done
    grep -q 'LAB PASS all deep sky journeys and return Earth' "$log"
    test "$(grep -c '^LAB PASS DSO index=' "$log")" -eq 6
    grep -q '^DSO_CATALOG loaded=.*milky_way=1' "$log"
    grep -q '^NAV selected Via lactea' "$log"
    if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      grep -q "^LAB PASS real time synchronization" "$log"
      grep -q "^LAB PASS illuminated tracking" "$log"
      if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then grep -q "^LAB PASS omitted star archive lookup" "$log"; fi
    fi
    if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      awk '/^SPHERE_BATCH / {for(i=1;i<=NF;i++){split($i,a,"=");if(a[1]=="old_draws")old+=a[2];if(a[1]=="actual_draws")actual+=a[2]}} END{exit !(actual>0 && actual<old)}' "$log"
    fi
    ! grep -Eq 'GL_ERROR|LAB FAIL|FATAL:|std::bad_alloc|unknown C\+\+ exception|CPUPOOL serial comparison FAIL' "$log"
    echo "PASS: five deep sky journeys, sprite submission, screenshots, return to Earth" | tee "$report/dso-result.txt"
  fi
  before="$(grep -c "^HEARTBEAT" "$log" || true)"
fi
# Keep the exact same session alive, without treating emulator liveness alone as success.
for i in $(seq 1 30); do kill -0 "$pid" 2>/dev/null || { echo 'FAIL: emulator exited during soak'; exit 1; }; sleep 1; done
import -window root "$report/after-soak.png"
if [[ "$lab" == 1 ]]; then
  after="$(grep -c "^HEARTBEAT" "$log" || true)"
  [[ "$after" -gt "$before" ]] || { echo "FAIL: native frame counter stalled"; exit 1; }
  ! grep -q "LAB FAIL" "$log"
  echo "PASS: catalog, time, required journeys and advancing frames" | tee "$report/regression-result.txt"
fi
cp "$log" "$report/port.log"
! grep -Eq "GL_ERROR|LAB FAIL|FATAL:|std::bad_alloc|CPUPOOL serial comparison FAIL" "$log"
printf 'PASS: native first-frame marker and 30-second process survival\nNOT FULLY TESTED: manual input, visual correctness, physical Vita stability\n' | tee "$report/result.txt"
 "$log"
    grep -q '^HUBBLE_DRAW_STATS ' "$log"
    grep -q '^PERF_TAIL ' "$log"
    grep -q '^MODEL_STATS ' "$log"
    ! grep -q '^MODEL_DRAW ' "$log"
    grep -q '^LAB MENU snapshot ' "$log"
    if [[ "$(basename "$vpk")" == *0.22-test* ]]; then grep -q '^LAB PASS current session log viewer' "$log"; fi
    ! grep -Eq 'TEXTURE missing_or_invalid textures/lores/(isspanel|isssolar|issrad)\\.jpg' "$log"
  fi
  grep -q "^LAB navigation Sol/Earth/ISS " "$log"
  grep -q "^LAB navigation Sol/Earth/Hubble " "$log"
  grep -q "^LAB navigation Sol/Neptune/Larissa " "$log"
  if [[ "$(basename "$vpk")" == *0.[456789]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    grep -q "LAB PASS packaged stellar catalog count" "$log"
    test "$(grep -c "^LAB PASS object " "$log")" -eq 8
  fi
  if [[ "$(basename "$vpk")" == *0.[89]-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    grep -q "LAB PASS pause menu state" "$log"
    grep -q "LAB PASS right stick zoom" "$log"
    grep -q "^STAR_GLOW BuildGaussianGlareTexture RGBA8 no_mips" "$log"
    if [[ "$(basename "$vpk")" == *0.9-test* || "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      grep -q "^NEON validation PASS" "$log"
      grep -q "^NEON bench " "$log"
    fi
  fi
  grep -q "LAB PASS time controls" "$log"
  import -window root "$report/last-planet.png"
  if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
    names=(milky-way andromeda m13 m44 m45 return-earth)
    for idx in 0 1 2 3 4 5; do
      ready=0
      for i in $(seq 1 180); do
        kill -0 "$pid" 2>/dev/null || { cat "$log"; exit 1; }
        if grep -Eq 'LAB FAIL|FATAL:|GL_ERROR|std::bad_alloc|unknown C\+\+ exception' "$log"; then cat "$log"; exit 1; fi
        if grep -q "^LAB DSO READY index=$idx " "$log"; then
          if grep -q "^LAB PASS DSO index=$idx " "$log"; then echo "FAIL: missed screenshot for $idx"; exit 1; fi
          import -window root "$report/dso-${names[$idx]}.png"
          ready=1; break
        fi
        sleep 1
      done
      [[ "$ready" == 1 ]] || { cat "$log"; echo "FAIL: DSO scene $idx never arrived"; exit 1; }
    done
    for i in $(seq 1 180); do
      kill -0 "$pid" 2>/dev/null || { cat "$log"; exit 1; }
      if grep -q 'LAB FAIL' "$log"; then cat "$log"; exit 1; fi
      if grep -q 'LAB PASS all deep sky journeys and return Earth' "$log"; then break; fi
      sleep 1
    done
    grep -q 'LAB PASS all deep sky journeys and return Earth' "$log"
    test "$(grep -c '^LAB PASS DSO index=' "$log")" -eq 6
    grep -q '^DSO_CATALOG loaded=.*milky_way=1' "$log"
    grep -q '^NAV selected Via lactea' "$log"
    if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      grep -q "^LAB PASS real time synchronization" "$log"
      grep -q "^LAB PASS illuminated tracking" "$log"
      if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then grep -q "^LAB PASS omitted star archive lookup" "$log"; fi
    fi
    if [[ "$(basename "$vpk")" == *0.[12][0-9]-test* ]]; then
      awk '/^SPHERE_BATCH / {for(i=1;i<=NF;i++){split($i,a,"=");if(a[1]=="old_draws")old+=a[2];if(a[1]=="actual_draws")actual+=a[2]}} END{exit !(actual>0 && actual<old)}' "$log"
    fi
    ! grep -Eq 'GL_ERROR|LAB FAIL|FATAL:|std::bad_alloc|unknown C\+\+ exception|CPUPOOL serial comparison FAIL' "$log"
    echo "PASS: five deep sky journeys, sprite submission, screenshots, return to Earth" | tee "$report/dso-result.txt"
  fi
  before="$(grep -c "^HEARTBEAT" "$log" || true)"
fi
# Keep the exact same session alive, without treating emulator liveness alone as success.
for i in $(seq 1 30); do kill -0 "$pid" 2>/dev/null || { echo 'FAIL: emulator exited during soak'; exit 1; }; sleep 1; done
import -window root "$report/after-soak.png"
if [[ "$lab" == 1 ]]; then
  after="$(grep -c "^HEARTBEAT" "$log" || true)"
  [[ "$after" -gt "$before" ]] || { echo "FAIL: native frame counter stalled"; exit 1; }
  ! grep -q "LAB FAIL" "$log"
  echo "PASS: catalog, time, required journeys and advancing frames" | tee "$report/regression-result.txt"
fi
cp "$log" "$report/port.log"
! grep -Eq "GL_ERROR|LAB FAIL|FATAL:|std::bad_alloc|CPUPOOL serial comparison FAIL" "$log"
printf 'PASS: native first-frame marker and 30-second process survival\nNOT FULLY TESTED: manual input, visual correctness, physical Vita stability\n' | tee "$report/result.txt"
