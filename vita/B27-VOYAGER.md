# B27
B26 compiled but failed even a solid red calibration frame: glReadPixels
returned black, so previous internal visibility tests were not reliable.
Replace the measurement with host X11 screenshots of the actual displayed
Vita3K window. The ARM app holds red/green calibration and visible/hidden/
visible repeat scenes for each Voyager, waiting for the host to acknowledge
each screenshot. Detect the calibrated viewport and require stable,
spatially coherent differences at the center against the hidden control.
No pass marker can come from draw submissions alone. Capture evidence in
diagnostic artifacts on failures. Keep B26 metre projection and B25 inspection
exposure, the 1 GB ceiling and all previous regression tests. Actual
rendering on physical hardware remains unverified.
