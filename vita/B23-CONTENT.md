# B23 — official community content expansion (experimental)
 
Source: pinned CelestiaContent 29b6d4bd6ac4792deffeada5444625a0a9de11df.
The build imports nine complete official addon directories (Apophis, Apollo,
Cassini/Huygens, Galileo, ISS, Mir, Mercury/Gemini, Mars spacecraft and Skylab).
These contain actual community-built geometry and authored ephemerides, not
fabricated models or invented orbit approximations. Original local textures
are retained byte for byte in the low-resolution lookup tier; license files
and upstream README/LICENSE.md accompany the package. Legacy duplicate
catalogs are removed. The known Hubble benchmark model and catalog remain
unchanged; no new Hubble model is claimed.

The hard archive limit is 1,000,000,000 bytes, checked before publication.
The package fails if an imported file is absent or differs from its staged
SHA-256. The smoke test also checks 18 actual expanded body handles.
This is a catalog load check, not a visual or trajectory accuracy guarantee.
Historical missions have real Beginning/Ending dates; change the simulation
date to the mission interval to see them. The new models may require additional
index-buffer, material, memory and trajectory profiling on real hardware.

Voyager 1/2: the identified Motherlode addon (355) has unknown redistribution
license, so it is not included. No fictional spacecraft or unlicensed assets
are added. External community addons require per-asset license review and
compatibility testing before inclusion. No public release is authorized.
