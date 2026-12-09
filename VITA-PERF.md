# Celestia Vita B07 — performance and artifact investigation

B07 keeps the compact modern catalogs and six-language loading screen. It changes the CPU-side star visibility traversal, not the astronomical calculations, star brightness limit, or display resolution.

## CPU cores

The render thread runs on CPU0 when affinity is accepted. Two persistent CPU-only workers request CPU1 and CPU2. Independent octree subtrees are processed in parallel and their callbacks are replayed on the render thread in the same order as the original traversal. The first parallel query is compared with a serial reference; a discrepancy disables the parallel path.

[CapUnlocker](https://github.com/GrapheneCt/CapUnlocker) can allow homebrew to use system-reserved CPU3. The application does not install a plugin or change taiHEN configuration. A third worker probes affinity mask `0x80000` and checks that it actually runs on CPU3 before participating. If denied or not verified, it falls back to the three ordinary application cores. CPU3 remains shared with system services; using it is not a promise of a speedup.

## Diagnostic files

Each launch rotates `ux0:data/CelestiaVita/port.log` to `port-prev.log`. Collect the new log after reproducing an artifact; include the screenshot and selected astronomical object.

- PERF: measured frames per second, input, simulation tick, render submission, swap, cache work and maximum measured frame duration. GPU sync is recorded separately if enabled. Render submission and swap are not independent hardware GPU timings.
- CPUPOOL: dispatched jobs, observed guest CPU IDs, wall time per lane, serial comparison result. These are not per-core hardware utilization percentages.
- CPU3 probe: return code, actual CPU ID, acceptance result.
- GL_ERROR: stage, frame, timestamp, error code and occurrence count. A frame with no error code can still contain visual corruption.
- TEXTURE: filename, dimensions, format, compression and mip count.
- DEPTH: sampled depth partitions and clipping distances.
- MEMORY / VIEW: graphics memory, selected object, distance and simulated Julian date.

Optional empty marker files in `ux0:data/CelestiaVita/` (read on launch):

| Marker | Effect |
|---|---|
| `trace.enable` | Log detailed depth and GL error diagnostics; can lower performance. |
| `gpu-sync.enable` | Synchronize GPU after draw to diagnose frame-lifetime artifacts. Can substantially lower FPS. |

Delete markers to return to default behavior. Compare the same object, view, clocks and time setting on hardware. Do not equate Vita3K host timing with native Cortex-A9 performance. No 30/60 FPS target or corrected visual fidelity is guaranteed until measured.

## B07 frame pacing and hardware validation

The 30 FPS ceiling is always active in the graphical loop. A monotonic 33,334 us budget per frame includes input, simulation, draw submission, swap and cache work; the unused budget is spent sleeping, not spinning. No catch-up bursts or CPU/GPU clock changes. Slow frames are not made faster by this limiter. The PACER line reports active work, actual wait, peak work and the number of frames exceeding the budget. PERF includes the pacing wait; cache_ms excludes it. Old serial.enable and cpu3.disable markers no longer alter the runtime worker policy; the internal serial correctness comparison and automatic fallback remain. B07 also splits dense local star ranges and deeper branches (previous commit); hardware visual correctness and actual minimum FPS are still unverified.
