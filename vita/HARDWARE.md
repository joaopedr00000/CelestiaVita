# B29 PERF60-HW: hardware budget and profiling

Base: the Vita3K-approved GFX2-PERF60 branch. Keep native 960x544, 60 FPS cap, original Celestia 1.6.4 astronomy, VitaGL and no rocket mode. No clock or kernel configuration is changed by the application.

## Memory policy
- Before VitaGL initialization, query SceAppMgrGetBudgetInfo, request the MiB-aligned difference to 381 MiB via sceAppMgrGrowMemory(size,0), then query again. DMR documents a 381 MiB maximum, tested on firmware 3.65. The return code alone is not evidence of expansion. If unsupported/denied, keep the original budget. No mini-app termination.
- Keep the existing 160 MiB newlib heap; this is reserved before main and is not the total application budget. Extra MAIN is available to VitaGL and other system allocations; it is not magically added to that fixed heap.
- Use VitaGL custom thresholds to reserve at least 32 MiB of free MAIN and 4 MiB CDRAM, cap the requested pools against 381/112 MiB. AppMgr totals and VitaGL pool counters have different scope; do not add them. Existing OS limits still apply, and this is not an interceptor of every malloc/GXM allocation.
- Preflight engine texture uploads with a conservative RGBA8 mip-chain estimate plus 256 KiB, against the larger individual available graphics pool (not their sum). This may reject otherwise valid compressed textures under memory pressure. Sampling is not a true instantaneous allocation high-water mark.
- Keep previous serial fallback and CPU3 affinity probe. CapUnlocker is installed by the operator under *KERNEL; no bundled kernel plugins.

## Measurements
HW_BUDGET records attempted and verified growth. APP_MEMORY/MEMORY report sampled peak, budget and headroom. CPUPOOL_LOAD reports wall-time share, not actual CPU utilization. BOTTLENECK marks only a CPU-side suspicion when main logic dominates and the frame budget is missed; GPU/bandwidth remain unmeasured. No inference of GPU saturation from swap time alone. The older logs remain compatible with existing tests.

Recommended manual clocks: 500 MHz CPU / 222 MHz GPU. Overclocking increases heat and may shorten hardware life. The application only records frequencies. Test with identical clocks and camera trajectory; use fps30.enable for the 30 FPS comparison, default for 60 FPS. Compare original astronomical simulation position/time, p95/p99, low1, input and draw times. The existing benchmark.enable performs fixed scene tests; it is not an exhaustive hardware validation.

## Retail evidence collector
On your PC, clone and configure https://github.com/shoui520/vita-agent-use following its README (firmware 3.65, operator pairing confirmation and VITA_AGENT_CONFIG_DIR). Install Python Pillow. Launch Celestia Vita and run:
```sh
python3 vita/retail_capture.py --agent /path/to/vita-agent-use/client/vita_agent.py --output evidence-01 --frames 12 --interval 0.25
```
This reads a console snapshot, captures fresh frames and downloads the application log. PNG converted from a JPEG capture is not lossless source evidence; original capture and reported format are retained. GIF capture cadence is not a frame-rate measurement. No plugin installation or system writes.

For CPU/GPU counters use https://github.com/Grarak/psp2-tooling and its RETAIL.md. It requires a configured Linux host, firmware 3.65 retail-cp support (tested PCH-2000), and legitimately obtained DevKit modules. Keep these modules private. Use whole-system per-core profiles and Razor captures against the exact revision; otherwise only wall-time estimates can be reported. No connected console or profiling session is assumed. Do not change kernel configuration automatically.

## Shader and source policy
Celestia uses OpenGL fixed-function paths; VitaGL maps those to sceGxm. VkVita is not used: the project does not target Vulkan/SDL3 GPU, and its coverage excludes compute. Toksvig filtering is designed for normal-map specular aliasing; the current Vita path removes normal/specular maps. Adding it now would not address the documented corruption and would add unnecessary cost. Shader instruction count/precision and throughput need actual generated GXP and GPU counters; no fabricated counts.

Use an authorized decrypted libshacccg.suprx from your own Vita. The local smoke runner accepts VITA_SHADER_COMPILER. Hosted CI accepts private authorized HTTPS URL and SHA256 via VITA_SHADER_COMPILER_URL and VITA_SHADER_COMPILER_SHA256 repository secrets. No automatic public third-party download. A missing module blocks graphical smoke and validated VPK publication; CPU smoke can still run. CI records this specific dependency block separately (exit 78 plus positive CPU evidence) and archives only a clearly labeled CPU-ONLY-GRAPHICS-UNTESTED candidate, never a validated release. Actual emulator regressions and invalid supplied module hashes still fail the job. Do not store module bytes in Git or publish them in artifacts.

References:
- https://github.com/GrapheneCt/DMR and DMR_Sample/main.c
- https://github.com/GrapheneCt/CapUnlocker
- https://docs.vitasdk.org/group__SceAppMgrUser.html
- https://github.com/vitasdk/vita-headers/blob/master/db/360/SceAppMgr.yml
- https://github.com/Rinnegatamante/vitaGL (custom threshold and pool APIs)
- https://github.com/DrDecki/vkvita/tree/main/docs
- https://www.psdevwiki.com/vita/Hardware
- https://www.psdevwiki.com/vita/Memory_Mapping
- https://github.com/Grarak/psp2-tooling
- https://github.com/shoui520/vita-agent-use
