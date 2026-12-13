# GFX2 physical Vita graphics diagnostic

The GFX1 hardware retest still showed artifacts. GFX2 keeps the no-rocket astronomy/online branch and the verified original opaque Earth albedo, but replaces the planetary mesh submission path: original scalar generation, no B09 mesh cache or NEON sphere generation, no B12 joined strips, packed position/normal and UV client streams, explicit row triangles, reset buffer bindings and texture units. No changes to installed user files. Star NEON and multicore remain intact. Cloud/night layers remain off initially and individually switchable under Advanced.

This is a diagnostic candidate, not a proven physical-hardware fix. Performance may regress due to the conservative path. CI must validate GFX2_SPHERE runtime evidence, VPK integrity, no rocket UI, and the existing Vita3K checks. On hardware test Earth on the illuminated side, zoom/rotate, then toggle atmosphere, clouds and night separately; save port.log and photos if corruption persists.
