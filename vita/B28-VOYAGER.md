# B28 Voyager
B27 screenshots demonstrate both probes missing; the host calibration passed.
Do not ship B27. Replace the B26 wrapper for close-range Voyager with an
explicit model submission path using CPU-transformed eye-space vertices in
metres, original CMOD vertices, normals, material albedo and texture UVs.
Draw short nonindexed batches with separate packed arrays and explicit
matrix/buffer/face/texture/depth state. This tests the legacy indexed mesh
submission and transform hypotheses together without changing other models.
The original geometry and ephemerides remain unchanged. Exposure is an
inspection aid, not a photometric model. Add projected coordinate bounds
and triangle counts to the existing strict host screenshot regression.
No visual-success claim until both calibrated screenshot comparisons pass.
