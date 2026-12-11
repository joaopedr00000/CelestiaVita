# B29 Voyager geometry integrity
B28 compiled and calibrated the display, yet both visible/hidden screenshots
were identical. Native draw count 20,390 triangles is not evidence of visible
geometry. Downloaded B28 diagnostics show projected X spans ~0.0025 NDC,
about one pixel at 960 px, while Y spans ~1.8 NDC. The source NASA GLB
declares nondegenerate 3-D coordinates; its Draco-compressed mesh bounds
after node scaling are about 7.75 x 11.04 x 16.91 model units.
B29 validates these decoded host bounds and writes standard binary CMOD
rather than decimal ASCII. Normalize both rotations and apply explicit
double-precision component transforms. Use the native 960x544 aspect and
an explicit perspective matrix. Log three source and view-space dimensions,
rotation norms/determinants, source aspect and FOV; include the data even
on visual failure. Original source, triangles, UVs, materials, textures,
physical radius and trajectories preserved. No validated visual repair
claim until calibrated screenshot comparisons pass.
