# Celestia Vita B06 — performance and artifact investigation

B06 keeps the compact modern catalogs and six-language loading screen. It changes the CPU-side star visibility traversal, not the astronomical calculations, star brightness limit, or display resolution.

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
| `cpu3.disable` | Skip optional CPU3 probing. |
| `serial.enable` | Disable parallel star traversal for a controlled comparison. |
| `trace.enable` | Log detailed depth and GL error diagnostics; can lower performance. |
| `gpu-sync.enable` | Synchronize GPU after draw to diagnose frame-lifetime artifacts. Can substantially lower FPS. |

Delete markers to return to default behavior. Compare the same object, view, clocks and time setting on hardware. Do not equate Vita3K host timing with native Cortex-A9 performance. No 30/60 FPS target or corrected visual fidelity is guaranteed until measured.
