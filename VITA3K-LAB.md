# Celestia Vita — internal acceptance laboratory

No VPK should be described as stable solely because it compiles or because the emulator process remains alive.

## Current automation
- `.github/workflows/vita3k-baseline.yml` reuses B02's exact VPK and verifies its SHA-256 before executing it.
- `.github/workflows/vita-port.yml` builds the real ARM engine, packages the candidate and runs the emulator. Automatic VPK upload is disabled; only diagnostic evidence is uploaded.
- `vita/vita3k-smoke.sh` installs the official emulator in a temporary isolated home, uses Xvfb and Mesa llvmpipe, verifies the emulator archive checksum, installs the official main firmware, executes the candidate, requires the application's first-frame log marker and takes screenshots. It checks process survival for 30 seconds. This is a smoke test, not a full regression suite; a hung app can remain alive.
- No commercial games, personal data, BIOS redistribution or proprietary firmware in artifacts.

## Required release validation (not yet passed)
| Area | Evidence |
| --- | --- |
| Boot | Cold boot three times, startup checkpoints, first real frame |
| Render | Screenshot verification of stars, planets, moons, galaxies, rings, atmosphere and HUD |
| Navigation | Select and travel to Sun, eight planets, Moon and deep-sky objects; valid camera distance, no crash |
| Time | Forward/reverse/pause; compare position changes to engine reference |
| Catalog | Load original catalogs, verify updated planet properties and names; document which catalogs remain legacy |
| Input | Physical button mapping, analog sticks, touchscreen and text search |
| Stability | Sustained advancing frames (heartbeat), repeated object navigation, no crash/hang |
| Persistence | Save/load favorites, clean relaunch, no invalid writes to app0 |
| Missing features | Explicitly record unsupported shadows and other desktop-only features; never count disabled code as implemented |
| Physical hardware | At least one real PS Vita smoke and sustained run, suspend/resume, GPU/heap compatibility |

The emulator can find many bugs but cannot guarantee real GPU, driver, memory or lifecycle behavior. Do not assert 100% native functionality without real hardware evidence. No official release until required tests are met.
