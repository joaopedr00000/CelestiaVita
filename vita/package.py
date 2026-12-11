#!/usr/bin/env python3
"""Package the native executable with the pinned, prepared upstream content."""
from pathlib import Path
import hashlib
import sys
import struct
import zipfile

root, build, output = (Path(p).resolve() for p in sys.argv[1:])
required = ["celestia.cfg", "data/stars.dat", "data/starnames.dat",
            "data/solarsys.ssc", "data/galaxies.dsc", "fonts/sans12.txf", "COPYING", "loading/background.raw", "loading/text.raw", "loading/menu-font.raw", "loading/menu-icons.raw", "loading/lucide-LICENSE.txt", "loading/cacert.pem", "loading/picojson-LICENSE.txt"]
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
for directory in ("data", "textures", "models", "fonts", "shaders", "extras", "extras-standard", "scripts", "locale", "content-credits", "loading"):
    for p in sorted((root / directory).rglob("*")):
        if p.is_file() and not p.is_symlink() and p.name not in ("Makefile.am", "Makefile.in", "Makefile", ".gitignore", ".gitattributes"):
            files[p.relative_to(root).as_posix()] = p
# Permanent user-approved LiveArea. Reject missing or altered artwork.
art = Path(__file__).resolve().parent / "livearea"
art_names = ("icon0.png", "livearea/contents/bg0.png", "livearea/contents/startup.png", "livearea/contents/template.xml")
if any((art / n).exists() for n in art_names):
    assert all((art / n).is_file() for n in art_names), "Incomplete LiveArea artwork"
    approved = {"icon0.png":"95e623a28e0375708dad7334f59a3626456c4dda04b3f457471c8950abdb2ab0","livearea/contents/template.xml":"47c8562f6a51187adaa8f9da462a0a7f0fb9324bf62ca1717ad7b33000de8dec","livearea/contents/startup.png":"342b0b9a3ce7f7abca57ff3f80bb1c061802b4a2a82f2fb69f8c07323ebdc74a","livearea/contents/bg0.png":"384442ac9764b68976c6c797784f7799762b3f4b8de4473c4f15d3a7c7e95245"}
    for name in art_names:
        assert hashlib.sha256((art/name).read_bytes()).hexdigest()==approved[name], "LiveArea asset changed: "+name
        files["sce_sys/" + name] = art / name
    for name,w,h in (("icon0.png",128,128),("livearea/contents/bg0.png",840,500),("livearea/contents/startup.png",280,158)):
        raw=(art/name).read_bytes()
        assert raw[:8]==b"\x89PNG\r\n\x1a\n" and struct.unpack_from(">II",raw,16)==(w,h) and raw[24:26]==bytes((8,3)), "Invalid Vita indexed PNG: "+name
    print("LiveArea original artwork packaged")
else:
    raise SystemExit("Required original LiveArea missing: install the four assets in vita/livearea; refusing incomplete VPK")
MAX_VPK_BYTES = 1_000_000_000  # decimal GB; strict ceiling
output.parent.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=False) as z:
    for name, p in sorted(files.items()):
        z.write(p, name)
if output.stat().st_size > MAX_VPK_BYTES:
    size=output.stat().st_size
    output.unlink()
    raise SystemExit(f"VPK exceeds 1 GB: {size} bytes")
with zipfile.ZipFile(output) as z:
    if z.testzip() is not None:
        raise SystemExit("VPK CRC validation failed")
    assert set(z.namelist()) == set(files)
    assert set(required + ["eboot.bin", "sce_sys/param.sfo"] + ["sce_sys/"+n for n in art_names]).issubset(z.namelist())
    assert z.read("sce_sys/param.sfo")[:4] == b"\x00PSF"
    assert z.read("eboot.bin")[:4] == b"SCE\x00"
    # Inspect the final archived SFO, not just the command-line flags.
    if (root / "content-manifest.json").is_file():
        sfo=z.read("sce_sys/param.sfo")
        magic,version,keys,data,count=struct.unpack_from("<4sIIII",sfo)
        attrs=[]
        for i in range(count):
            keyoff,fmt,length,maxlen,offset=struct.unpack_from("<HHIII",sfo,20+i*16)
            key=sfo[keys+keyoff:sfo.index(bytes(1),keys+keyoff)]
            if key==b"ATTRIBUTE2":
                assert fmt==0x0404 and length==4, "ATTRIBUTE2 must be uint32"
                attrs.append(struct.unpack_from("<I",sfo,data+offset)[0])
        assert attrs==[12], f"Extended memory missing or invalid: {attrs}"
        print("Verified packaged ATTRIBUTE2=12 (+109 MiB)")
    assert any(n.startswith("textures/lores/") and n.endswith(".dds") for n in z.namelist())
    assert not any(n.startswith(("textures/medres/","textures/hires/")) for n in z.namelist())
    assert not any(n.startswith("textures/") and n.endswith(".ctx") for n in z.namelist())
    # B19: verify original literal material maps in the actual VPK.
    if "content-manifest.json" in z.namelist():
        import json
        manifest=json.loads(z.read("content-manifest.json"))
        addons=manifest.get("official_addons",{})
        assert len(addons.get("names",[]))==9, "Incomplete official addon expansion"
        for name,entry in addons["files"].items():
            assert z.getinfo(name).file_size==entry["bytes"], "Addon size changed: "+name
            assert hashlib.sha256(z.read(name)).hexdigest()==entry["sha256"], "Addon content changed: "+name
        for old in ("apollo.ssc","shroxclassic.ssc","shroxmars.ssc","skylab.ssc"):
            assert "extras/"+old not in z.namelist(), "Duplicate legacy catalog: "+old
        print("Verified official addons:",len(addons["names"]),"files:",len(addons["files"]))
        materials=manifest.get("model_materials",{})
        for entry in materials.get("restored",[]):
            name="textures/lores/"+entry["name"]
            assert hashlib.sha256(z.read(name)).hexdigest()==entry["sha256"], "Model material changed: "+name
        print("Verified literal model materials:",len(materials.get("restored",[])),"unresolved:",len(materials.get("unresolved",[])))
    assert "content-credits/voyager.json" in z.namelist(), "Missing Voyager catalog"
    import json
    voyager=json.loads(z.read("content-credits/voyager.json"))
    assert set(voyager["trajectories"])=={"1","2"} and voyager["triangles"]>100
    for name,digest in voyager["files"].items():
        assert hashlib.sha256(z.read(name)).hexdigest()==digest, "Voyager asset mismatch: "+name
    print("Verified Voyager models and both sampled trajectories")
    if "content-credits/hubble-offline.json" in z.namelist():
        import json
        hubble=json.loads(z.read("content-credits/hubble-offline.json"))
        for name,digest in hubble["files"].items():
            assert hashlib.sha256(z.read(name)).hexdigest()==digest, "Hubble variant mismatch: "+name
        assert hubble["normal"]["groups_after"]==20 and hubble["ceiling"]["groups_after"]==2
        print("Verified Hubble offline, original and ceiling variants in final VPK")
    assert z.getinfo("loading/background.raw").file_size==512*512*3
    assert z.getinfo("loading/text.raw").file_size==1024*512*4
    assert z.getinfo("loading/menu-font.raw").file_size==512*512*4
    assert z.getinfo("loading/menu-icons.raw").file_size==512*256*4
    assert b"ISC License" in z.read("loading/lucide-LICENSE.txt")
    assert b"BEGIN CERTIFICATE" in z.read("loading/cacert.pem")
    print("Verified VPK:", len(z.namelist()), "entries")
digest = hashlib.sha256(output.read_bytes()).hexdigest()
output.with_suffix(".vpk.sha256").write_text(digest + "  " + output.name + "\n")
print(output.name, output.stat().st_size, "bytes; SHA256", digest)
