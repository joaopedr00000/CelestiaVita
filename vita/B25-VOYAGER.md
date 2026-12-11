# B25 — Voyager visibility regression
Physical B24 log: catalogue loaded, Voyager 1 selected, arrived at 35 m, three
1024x1024 textures loaded, four groups drawn each frame. No evidence of missing
catalogue. A draw submission is not a visible image.
Use an explicitly non-photometric inspection exposure on both probes by default
(the original engine's unlit material path). Keep all geometry, textures,
ephemerides and dimensions. To compare normal illumination, create
ux0:data/CelestiaVita/voyager-physical-light.enable and restart. The exact
underlying fixed-function lighting failure is not proven; this is a scoped
workaround with a regression test, not a physical-lighting repair.
Respect GLTF OPAQUE material alpha rules, avoiding unnecessary blended
depth-write-disabled rendering. Prevent landing on spacecraft.
The normal graphical lab now travels to both twins at the reported epoch and
compares the same central framebuffer with the body visible and hidden.
The candidate requires at least 128 changed bright pixels for each target.
This checks visible geometry, not visual fidelity or physical lighting.
No release or physical-hardware success claimed until tested.
