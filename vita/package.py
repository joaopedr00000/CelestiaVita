#!/usr/bin/env python3
"""Package the native executable with the pinned, prepared upstream content."""
from pathlib import Path
import hashlib
import sys
import zipfile

root, build, output = (Path(p).resolve() for p in sys.argv[1:])
required = ["celestia.cfg", "data/stars.dat", "data/starnames.dat",
            "data/solarsys.ssc", "data/galaxies.dsc", "fonts/sans12.txf", "COPYING"]
for name in required:
    if not (root / name).is_file() or (root / name).stat().st_size == 0:
        raise SystemExit("Required data missing: " + name)
for name in ("eboot.bin", "param.sfo"):
    if not (build / name).is_file() or (build / name).stat().st_size == 0:
        raise SystemExit("Required executable metadata missing: " + name)
files = {"eboot.bin": build / "eboot.bin", "sce_sys/param.sfo": build / "param.sfo"}
for name in ("celestia.cfg", "COPYING", "controls.txt", "README", "README.md", "AUTHORS", "content-manifest.json"):
    p = root / name
    if p.is_file():
        files[name] = p
for p in root.glob("*.cel"):
    files[p.name] = p
for directory in ("data", "textures", "models", "fonts", "shaders", "extras", "extras-standard", "scripts", "locale", "content-credits"):
    for p in sorted((root / directory).rglob("*")):
        if p.is_file() and not p.is_symlink() and p.name not in ("Makefile.am", "Makefile.in", "Makefile", ".gitignore", ".gitattributes"):
            files[p.relative_to(root).as_posix()] = p
output.parent.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=False) as z:
    for name, p in sorted(files.items()):
        z.write(p, name)
with zipfile.ZipFile(output) as z:
    if z.testzip() is not None:
        raise SystemExit("VPK CRC validation failed")
    assert set(z.namelist()) == set(files)
    assert set(required + ["eboot.bin", "sce_sys/param.sfo"]).issubset(z.namelist())
    assert z.read("sce_sys/param.sfo")[:4] == b"\x00PSF"
    assert z.read("eboot.bin")[:4] == b"SCE\x00"
    assert any(n.startswith("textures/medres/") and n.endswith((".jpg", ".png", ".dds")) for n in z.namelist())
    print("Verified VPK:", len(z.namelist()), "entries")
digest = hashlib.sha256(output.read_bytes()).hexdigest()
output.with_suffix(".vpk.sha256").write_text(digest + "  " + output.name + "\n")
print(output.name, output.stat().st_size, "bytes; SHA256", digest)
