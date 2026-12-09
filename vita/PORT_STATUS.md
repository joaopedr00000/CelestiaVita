# Celestia Vita — development branch
This branch is not an installable release. The target is the real Celestia 1.6.4 engine, using a separate native Vita frontend. The fork's existing master is untouched.
## Current
- Native platform and controller/touch input adapter, original core lifecycle, diagnostics.
- Pinned upstream preparation and cross-compile target. Not yet compiled.
- No VPK packaging or release.
## Acceptance gate
Required before first user-facing build: successful ARM link; catalogs and original textures packaged with their licenses; launch and stable rendering; stars/galaxies; textured planets and moons; accurate original orbital/time simulation; navigation and object selection including name search; atmosphere/shadows/eclipses where supported; usable input and UI; smoke test of suspend/resume and repeated navigation. Performance tuning can be deferred, but crashes and nonfunctional core features cannot.
## Known blockers
Desktop OpenGL legacy functions and ARB shader interfaces must be audited against vitaGL; the current resolver does not emulate unsupported extensions. Runtime filesystem semantics, native name entry, and data packaging remain pending. The Vita shader compiler is a prerequisite. Do not treat compiling an ELF as proof of a functional port.
