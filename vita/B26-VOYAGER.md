# B26 — Voyager projection and framebuffer diagnosis
B25 built 172,503,405 bytes, loaded both probes and reached Voyager 1 at
35.000 m, but its visibility test returned changed=0 bright=0. No validated
VPK was published. B25 unlit exposure and opaque-texture correction remain.
B26 adds a close-range metre-scale projection for the two Voyager models
only, with equal scaling of model-view and clipping planes, preserving the
physical sizes, orbital vectors, perspective and depth ordering. Temporarily
disable face culling for thin probe geometry. Restore all altered state.
The test validates front-buffer readback using red and green calibration
frames after swap, then compares the visible/hidden spacecraft at the same
camera position. It keeps the 128 bright changed pixel requirement for both.
This is a compatibility hypothesis, not a confirmed visual repair.
1 GB package ceiling, complete existing regression suite and no public release.
