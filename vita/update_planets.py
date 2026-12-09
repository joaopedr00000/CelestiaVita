#!/usr/bin/env python3
"""Update the legacy catalog without importing incompatible 1.7 syntax.
Source: https://ssd.jpl.nasa.gov/planets/phys_par.html (checked 2026-12-09).
Equatorial radii, km; orbital and rotational models remain untouched.
"""
import pathlib, re, sys
root = pathlib.Path(sys.argv[1])
path = root / "data/solarsys.ssc"
text = path.read_text()
radii = {
    "Mercury": "2440.53", "Venus": "6051.8", "Earth": "6378.1366",
    "Mars": "3396.19", "Jupiter": "71492", "Saturn": "60268",
    "Uranus": "25559", "Neptune": "24764", "Pluto": "1188.3",
}
for name, radius in radii.items():
    header = re.compile(r'^"'+name+r'(?::[^"]*)?"\s+"Sol"\s*\{', re.M)
    matches = list(header.finditer(text))
    if len(matches) != 1:
        raise SystemExit(f"{name}: expected exactly one Solar System definition")
    start = matches[0].end()
    # Radius precedes nested definitions in these pinned upstream entries.
    match = re.match(r'(?:(?![{}]).)*?^([ \t]*Radius[ \t]+)([\d.]+)', text[start:], re.M | re.S)
    if not match:
        raise SystemExit(f"{name}: radius missing before nested definitions")
    a, b = start+match.start(2), start+match.end(2)
    text = text[:a]+radius+text[b:]
    print(f"{name}: equatorial radius {radius} km")
path.write_text(text)
