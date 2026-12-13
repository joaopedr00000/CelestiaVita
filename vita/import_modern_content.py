#!/usr/bin/env python3
"""Stage current official CelestiaContent for the 1.6.4 Vita engine.
A candidate, not proof of compatibility. Fail on unknown unit syntax.
Preserve source provenance; never synthesize a surface or an orbit.
"""
import hashlib, json, pathlib, re, shutil, struct, sys, subprocess, math, os
from collections import Counter
from PIL import Image, ImageChops, ImageStat

root, modern = [pathlib.Path(p).resolve() for p in sys.argv[1:3]]
report = pathlib.Path(sys.argv[3]).resolve()
report.mkdir(parents=True, exist_ok=True)
commit = subprocess.check_output(["git","-C",str(modern),"rev-parse","HEAD"],text=True).strip()
expected="29b6d4bd6ac4792deffeada5444625a0a9de11df"
if commit != expected:
    raise SystemExit("Unexpected content revision "+commit)
stars = ["stars-named.stc","stars-charm2.stc","stars-visualbins.stc",
         "stars-spectbins.stc","whitedwarfs.stc","pulsars.stc","extrasolar.stc",
         "stars-revised.stc","stars-near.stc"]
solar = ["solarsys.ssc","dwarfplanets.ssc","asteroids.ssc","comets.ssc",
         "interstellar.ssc","outersys.ssc","minormoons.ssc","extrasolar.ssc",
         "merc_locs.ssc","venus_locs.ssc","earth_locs.ssc","moon_locs.ssc",
         "mars_locs.ssc","marsmoons_locs.ssc","jupitermoons_locs.ssc",
         "saturnmoons_locs.ssc","uranusmoons_locs.ssc","neptunemoons_locs.ssc",
         "dwarfplanets_locs.ssc","asteroids_locs.ssc","ring_locs.ssc","world-capitals.ssc"]
deep = ["galaxies.dsc","globulars.dsc","openclusters.dsc"]
conversions=Counter()
files={}
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
def remember(src,dst):
    files[str(dst.relative_to(root))]={"source":str(src.relative_to(modern)),"sha256":digest(dst)}
def copy(src,dst):
    dst.parent.mkdir(parents=True,exist_ok=True)
    shutil.copy2(src,dst)
    remember(src,dst)
def normalize(s, name):
    # Legacy parser does not understand explicit <unit> tokens.
    # Mass is retained in the original source; old runtime has no reliable
    # unit-aware mass handling, so omit those attributes rather than mislabel.
    # Match lexical tokens, tracking nested property groups, so orbital
    # and rotational periods never receive the same implicit unit.
    stack=[]
    previous=""
    tokens=re.compile(r'#[^\n]*|"(?:\\.|[^"\\])*"|(?P<key>\b\w+)[ \t]*<(?P<unit>[^>\n]+)>[ \t]*(?P<num>[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?)|[{}]|\b[A-Za-z_]\w*')
    def change(m):
        nonlocal previous
        token=m.group()
        if token.startswith(('#','"')): return token
        if token=="{":
            stack.append(previous); return token
        if token=="}":
            if stack: stack.pop()
            return token
        if m.group("key") is None:
            previous=token
            return token
        key,unit,num=m.group("key","unit","num")
        conversions[f"{key}<{unit}>"]+=1
        if key=="Mass" and unit=="kg":
            return "# modern Mass<kg> "+num+" (not consumed by 1.6 runtime)"
        factors={("Distance","pc"):3.2615637771674333,
                 ("Radius","cm"):1e-5,("Radius","rS"):695700.0,
                 ("Radius","rJ"):71492.0}
        days={"d":1.0,"h":1/24,"min":1/1440}
        if key=="Period" and unit in days:
            if stack and stack[-1] in ("EllipticalOrbit","SampledOrbit","SampledTrajectory","ScriptedOrbit"):
                return "VitaPeriodDays "+format(float(num)*days[unit],".15g")
            if stack and stack[-1] in ("UniformRotation","PrecessingRotation"):
                return "Period "+format(float(num)*days[unit]*24,".15g")
            raise ValueError(f"{name}: unknown period context {stack}")
        if key=="PrecessionPeriod" and unit in days:
            return key+" "+format(float(num)*days[unit]/365.25,".15g")
        if (key,unit) not in factors:
            raise ValueError(f"{name}: unsupported unit {key}<{unit}>")
        return key+" "+format(float(num)*factors[key,unit],".15g")
    s=tokens.sub(change,s)
    # Explicit unit syntax not handled above is a hard error.
    for line in s.splitlines():
        if re.search(r'\b\w+\s*<[^>]+>',re.sub(r'"(?:\\.|[^"\\])*"\s*|#[^\n]*', "", line)):
            raise ValueError(f"{name}: remaining unit syntax: {line[:160]}")
    return s
for name in stars+solar+deep:
    src=modern/"data"/name; dst=root/"data"/name
    dst.write_text(normalize(src.read_text(encoding="utf-8-sig"),name),encoding="utf-8")
    remember(src,dst)
# Compact deep-sky profile: retain the Milky Way, Messier objects and
# prominent named galaxies; keep the major numbered asteroids and comets.
# Record every omitted object by name for audit. Full source stays pinned.
pruned={}
if os.environ.get("VITA_DEEP_PROFILE","full")=="compact":
    groups={
        "galaxies.dsc":r"(?i)(?:^|:)(?:Milky Way|M\s*\d+|Andromeda Galaxy|Triangulum Galaxy|Large Magellanic Cloud|Small Magellanic Cloud|NGC 5128|NGC 253|NGC 2403|NGC 55)(?:$|:)",
        "globulars.dsc":r"(?i)(?:^|:)(?:M\s*\d+|47 Tuc|Omega Cen|NGC 104|NGC 5139)(?:$|:)",
        "openclusters.dsc":r"(?i)(?:^|:)(?:M\s*\d+|Pleiades|Hyades|NGC 869|NGC 884)(?:$|:)",
        "asteroids.ssc":r"(?i)(?:^|:)(?:\d+\s+)?(?:Pallas|Juno|Vesta|Hygiea|Eros|Itokawa|Bennu|Ryugu|Apophis|Gaspra|Ida|Dactyl|Psyche|Davida|Europa|Sylvia)(?:$|:)",
        "comets.ssc":r"(?i)(?:^|:)(?:\d+P\s+)?(?:Halley|Encke|Holmes|Hale-Bopp|Hyakutake|67P(?:/.*)?|Churyumov-Gerasimenko|Tempel 1|Wild 2|Shoemaker-Levy 9|NEOWISE)(?:$|:)"
    }
    for name,pattern in groups.items():
        f=root/"data"/name
        t=f.read_text()
        # Top-level declarations start at column 0; preserve complete blocks.
        header=r'(?m)^(?:(?:Galaxy|Globular|OpenCluster|Nebula|Modify|Replace|Add|ReferencePoint)\s+)?"([^"\n]+)"'
        matches=list(re.finditer(header,t))
        if not matches: raise ValueError("No catalog declarations "+name)
        chunks=[t[:matches[0].start()]]
        omitted=[]
        for i,m in enumerate(matches):
            block=t[m.start():matches[i+1].start() if i+1<len(matches) else len(t)]
            if re.search(pattern,m.group(1)): chunks.append(block)
            else: omitted.append(m.group(1))
        if len(omitted)==len(matches): raise ValueError("Pruning removed every entry "+name)
        f.write_text("".join(chunks))
        remember(modern/"data"/name,f)
        pruned[name]={"source":len(matches),"retained":len(matches)-len(omitted),"omitted":omitted}
        print("Compact catalog",name,len(matches)-len(omitted),"/",len(matches))
for name in ["stars.dat","starnames.dat","starxindex-hd.dat","starxindex-sao.dat","asterisms.dat","boundaries.dat"]:
    copy(modern/"data"/name,root/"data"/name)
# Confirm the binary record layout against the original 1.6 reader.
p=root/"data/stars.dat"
with p.open("rb") as f:
    magic,version,count=struct.unpack("<8sHI",f.read(14))
if magic!=b"CELSTARS" or version!=0x100 or p.stat().st_size!=14+20*count:
    raise SystemExit("Incompatible stellar binary layout")
print("Official complete binary stellar catalog:",count,"records")
# Keep modern measurements, all named stars, Hipparcos IDs and catalog
# dependencies. The cutoff uses APPARENT (not absolute) magnitude from Sol.
source_count=count
# Preserve the complete official catalog on disk independently of the resident set.
copy(modern/"data"/"stars.dat",root/"data"/"stars-full.dat")
raw=p.read_bytes()
records=memoryview(raw)[14:]
profile=os.environ.get("VITA_STAR_PROFILE","compact")
if profile not in ("compact","full"): raise ValueError("Invalid stellar profile")
required_ids={0}
name_ids={}
for line in (modern/"data/starnames.dat").read_text(encoding="utf-8-sig").splitlines():
    fields=line.split(":")
    if fields[0].isdigit():
        ident=int(fields[0]); required_ids.add(ident)
        for name in fields[1:]: name_ids[name.strip().casefold()]=ident
# All explicit STC catalog identifiers and references, including fainter
# exoplanet hosts and barycenters, must survive the brightness cut.
for name in stars+solar:
    txt=(modern/"data"/name).read_text(encoding="utf-8-sig")
    txt=re.sub(r'(?m)#[^\n]*','',txt)
    if name.endswith(".stc"):
        required_ids.update(int(x) for x in re.findall(r'(?m)^\s*(?:(?:Modify|Replace|Add|Barycenter|Star)\s+)*(\d+)\s*(?=["{\n])',txt))
        required_ids.update(int(x) for x in re.findall(r'\bOrbitBarycenter\s+(\d+)',txt))
    required_ids.update(int(x) for x in re.findall(r'\bHIP\s+(\d+)',txt,re.I))
    for alias in re.findall(r'"([^"\n]+)"',txt):
        for part in alias.split(":"):
            ident=name_ids.get(part.strip().casefold())
            if ident is not None: required_ids.add(ident)
# Keep HD/SAO host references if present in any catalog (cross-index records
# are uint32 external ID + uint32 internal ID after the ten-byte header).
for name,prefix in [("starxindex-hd.dat","HD"),("starxindex-sao.dat","SAO")]:
    wanted=set()
    for cat in stars+solar:
        wanted.update(int(x) for x in re.findall(r'\b'+prefix+r'\s+(\d+)',(modern/"data"/cat).read_text(encoding="utf-8-sig"),re.I))
    x=(modern/"data"/name).read_bytes()
    if x[:8]!=b"CELINDEX" or len(x)<10 or (len(x)-10)%8:
        raise ValueError("Unknown cross-index layout "+name)
    required_ids.update(internal for external,internal in struct.iter_unpack("<II",x[10:]) if external in wanted)
kept=[]
full_index=[]
for i,(ident,x,y,z,absolute,spectral) in enumerate(struct.iter_unpack("<IfffhH",records)):
    full_index.append((ident,i))
    distance=math.sqrt(x*x+y*y+z*z)
    apparent=absolute/256.0+5*math.log10(max(distance,1e-9)/32.61563777167433)
    if profile=="full" or ident<=120404 or ident in required_ids or apparent<=8.0:
        kept.append((ident,i))
full_index.sort()
assert len(full_index)==source_count and all(full_index[i-1][0]<full_index[i][0] for i in range(1,len(full_index))), "Duplicate stellar identifier"
archive=root/"data/stars-full.dat"
with archive.open("wb") as f:
    f.write(struct.pack("<8sHI",magic,version,source_count))
    for _,i in full_index: f.write(records[i*20:(i+1)*20])
assert archive.stat().st_size==14+20*source_count
remember(modern/"data/stars.dat",archive)
resident_ids={n for n,_ in kept}
for ident,_ in full_index:
    if ident not in resident_ids:
        (root/"data/archive-test-id.txt").write_text(str(ident)+"\n")
        break
del full_index,resident_ids
kept.sort()
count=len(kept)
if count<90000 or count>source_count: raise ValueError("Unexpected selected star count")
if profile=="compact" and count>=source_count: raise ValueError("Compact profile did not reduce catalog")
with p.open("wb") as f:
    f.write(struct.pack("<8sHI",magic,version,count))
    for _,i in kept: f.write(records[i*20:(i+1)*20])
print(f"Stellar profile {profile}: retained {count} / {source_count} binary records")
remember(modern/"data/stars.dat",p)
del kept,records,raw
for src in (modern/"data").glob("*.license"):
    copy(src,root/"data"/src.name)

cfg=root/"celestia.cfg"
s=cfg.read_text()
for key,names in [("StarCatalogs",stars),("SolarSystemCatalogs",solar),("DeepSkyCatalogs",deep)]:
    s,n=re.subn(r'(?m)^(\s*'+key+r'\s*)\[[^\]]*\]',lambda m:m.group(1)+"[ "+ " ".join('"data/'+x+'"' for x in names)+" ]",s,count=1)
    if n!=1: raise ValueError("Missing config key "+key)
s=s.replace("data/hdxindex.dat","data/starxindex-hd.dat").replace("data/saoxindex.dat","data/starxindex-sao.dat")
# Old Gliese cross-index is for the old HIP catalog, not this snapshot.
s=re.sub(r'(?m)^\s*GlieseCrossIndex[^\n]*',"",s)
s=re.sub(r'(?ms)^StarTextures\s*\{[^}]*\}', '''StarTextures
{
 Default "astar.*"
 O "ostar.*"
 B "bstar.*"
 A "astar.*"
 F "fstar.*"
 G "gstar.*"
 K "kstar.*"
 M "mstar.*"
 C "redgiant.*"
 R "redgiant.*"
 N "redgiant.*"
 S "redgiant.*"
 WC "ostar.*"
 WN "ostar.*"
 WO "ostar.*"
 L "lstar.*"
 T "browndwarf.*"
 Y "exo-class4night.*"
 WD "whitedwarf.*"
 NeutronStar "ostar.*"
}''',s,count=1)
cfg.write_text(s)

# B23: import real, upstream-distributed community spacecraft and asteroid
# addons, including their original geometry, sampled ephemerides and licenses.
# Hubble remains pinned to 1.6.4 for the validated B22 offline benchmark.
# Replace whole addon directories; never leave competing legacy SSC definitions.
addon_names = ("99942_apophis", "apollo", "cassini", "galileo", "iss",
               "mir", "shroxclassic", "shroxmars", "skylab")
addon_records = {}
for name in addon_names:
    srcdir = modern/"extras-standard"/name
    destdir = root/"extras-standard"/name
    if not srcdir.is_dir(): raise ValueError("Missing official addon "+name)
    if destdir.exists(): shutil.rmtree(destdir)
    for src in sorted(srcdir.rglob("*")):
        if not src.is_file() or src.name == "CMakeLists.txt": continue
        rel = src.relative_to(srcdir)
        # The Vita renderer uses the low-resolution texture tier. Preserve
        # addon-local literal material names and exact original texture bytes.
        parts = list(rel.parts)
        if len(parts)>=3 and parts[0]=="textures" and parts[1]=="medres":
            parts[1]="lores"
        dst=destdir.joinpath(*parts)
        if dst.exists(): raise ValueError("Addon path collision "+str(dst))
        if src.suffix.lower()==".ssc":
            dst.parent.mkdir(parents=True,exist_ok=True)
            dst.write_text(normalize(src.read_text(encoding="utf-8-sig"),str(rel)),encoding="utf-8")
            remember(src,dst)
        else:
            copy(src,dst)
        addon_records[str(dst.relative_to(root))]={
            "source":str(src.relative_to(modern)), "sha256":digest(dst),
            "bytes":dst.stat().st_size}
    if not list(destdir.glob("*.ssc")): raise ValueError("Missing addon SSC "+name)
    # Check exact model and sampled-trajectory dependencies before packaging.
    for cat in destdir.glob("*.ssc"):
        txt=re.sub(r'(?m)#[^\n]*','',cat.read_text())
        for field,folder in (("Mesh","models"),("Source","data")):
            for asset in re.findall(r'\b'+field+r'\s+"([^"]+)"',txt):
                if not (destdir/folder/asset).is_file() and not (root/folder/asset).is_file() and not (modern/folder/asset).is_file():
                    raise ValueError(f"{name}: missing {field} {asset}")
# The legacy release ships these four catalogs in extras/, not extras-standard/.
for name in ("apollo.ssc","shroxclassic.ssc","shroxmars.ssc","skylab.ssc"):
    old=root/"extras"/name
    if not old.is_file(): raise ValueError("Expected legacy catalog missing "+name)
    old.unlink()
print("B23 official addons:",len(addon_names),"files",len(addon_records),
      "uncompressed bytes",sum(x["bytes"] for x in addon_records.values()))

# Official textures use the same equirectangular orientation as their new
# catalog definitions. Keep alpha and original color channels; no contrast,
# saturation, gamma or AI changes. Cap dimensions to 2048 (lores 1024).
exts={".jpg",".jpeg",".png",".dds"}
# B19: material maps use literal names, unlike planetary wildcard maps.
# Capture original assets before tier pruning or format conversion. Include
# both legacy and modern model references, including binary 3DS/CMOD strings.
model_refs=set()
for tree in (root,modern):
    for model in sorted(p for folder in (tree/"models",tree/"extras-standard",tree/"extras") for p in folder.rglob("*")):
        if model.is_file() and model.suffix.lower() in {".3ds",".cmod",".cms"}:
            for hit in re.findall(rb'[A-Za-z0-9_+.-]{1,96}\.(?:jpe?g|png|dds|bmp|tga)\b',model.read_bytes(),re.I):
                model_refs.add(hit.decode("ascii"))
# Explicit missing references seen on physical hardware, not guessed assets.
model_refs.update(("isscup.jpg","issku.jpg","issp2.jpg","iss_un.jpg","graple.jpg","nasda.jpg","issusaf.jpg","issku2.jpg","iss_dcs.jpg","iss_dc.jpg","issusa.jpg","issred.jpg","issleo.jpg","issins.jpg","metalcon.jpg","issmod.jpg","isscover.jpg","issku1.jpg","issb2.jpg","isszmod.jpg","issb.jpg","isspanel.jpg","issdot.jpg","issb44.jpg","issbs.jpg","issesa.jpg","issrad.jpg","issmb.jpg","issdish.jpg","questcov.jpg","issbso2.jpg","issbso.jpg","isssolar.jpg","isscov2.jpg","issb3.jpg","isshand.jpg","d_ring.jpg"))
import tempfile
material_dir=pathlib.Path(tempfile.mkdtemp(prefix="vita-materials-"))
material_sources={}
for tree in (root,modern):
    for folder in (tree/"textures",tree/"models",tree/"extras-standard",tree/"extras"):
        for candidate in sorted(folder.rglob("*")):
            if candidate.is_file() and candidate.suffix.lower() in exts:
                material_sources[candidate.name.lower()]=candidate
restored_materials=[]
missing_materials=[]
for name in sorted(model_refs):
    src=material_sources.get(name.lower())
    if src is None:
        missing_materials.append(name)
        continue
    # Preserve byte-identical original filename and format; do not substitute
    # another surface or make up missing labels.
    shutil.copy2(src,material_dir/name)
    origin="legacy-1.6.4" if src.is_relative_to(root) else "modern-"+commit
    relative=str(src.relative_to(root if origin=="legacy-1.6.4" else modern))
    restored_materials.append({"name":name,"source":relative,"origin":origin,"sha256":digest(src)})
    # The addon-local lookup also uses lores. Preserve addon-local names
    # rather than relying exclusively on the common texture namespace.
    for parent in src.parents:
        if parent.name=="textures" and parent.parent!=root and parent.is_relative_to(root):
            local=parent/"lores"/name
            local.parent.mkdir(parents=True,exist_ok=True)
            if local!=src: shutil.copy2(src,local)
            break

# Capture the proven legacy day map before pruning any original textures.
# Its RGB channels are a true colour albedo; the original alpha is not opacity.
legacy_reference=root/"textures/lores/earth.png"
legacy_candidate=root/"textures/medres/earth.png"
with Image.open(legacy_reference) as im:
    legacy_ref=im.convert("RGB")
legacy_source=legacy_reference
legacy_day=legacy_ref.copy()
if legacy_candidate.is_file():
    with Image.open(legacy_candidate) as im:
        candidate=im.convert("RGB")
    comparison=candidate.resize(legacy_ref.size,Image.Resampling.LANCZOS)
    error=sum(ImageStat.Stat(ImageChops.difference(legacy_ref,comparison)).mean)/3
    if error<30 and candidate.width>=legacy_ref.width:
        legacy_day=candidate
        legacy_source=legacy_candidate
    print("EARTH_DAY legacy medres/lores mean absolute RGB difference:",round(error,2))
legacy_sha=digest(legacy_source)
legacy_day.thumbnail((1024,512),Image.Resampling.LANCZOS)
# Force exactly 4-byte pixels, with fully opaque alpha (native Vita format).
legacy_day=legacy_day.convert("RGBA")
legacy_day.putalpha(255)
chosen={}
for tier in ["lores","medres","hires"]:
    for src in sorted((modern/"textures"/tier).glob("*")):
        if src.suffix.lower() in exts:
            chosen[src.stem.lower()]=src
def resized(src,dst,cap):
    dst.parent.mkdir(parents=True,exist_ok=True)
    with Image.open(src) as im:
        if max(im.size)<=cap:
            shutil.copy2(src,dst)
        else:
            im.thumbnail((cap,cap),Image.Resampling.LANCZOS)
            if dst.suffix.lower() in (".jpg",".jpeg"):
                im.convert("RGB").save(dst,quality=95,subsampling=0)
            elif dst.suffix.lower()==".png":
                im.save(dst)
            else:
                # DDS source requiring resize: preserve alpha as PNG and
                # keep the catalog's wildcard selection, no lossy DXT pass.
                dst=dst.with_suffix(".png")
                im.save(dst)
    remember(src,dst)
for stem,src in chosen.items():
    for tier,cap in [("lores",2048 if stem=="earth" else 1024)]:
        folder=root/"textures"/tier
        # Avoid wildcard selection finding stale legacy texture with same stem.
        for old in folder.glob(src.stem+".*"):
            if old.suffix.lower() in exts: old.unlink()
        resized(src,folder/src.name,cap)
        if stem=="earth":
            # Test original-color uncompressed day map instead of DXT5.
            existing=next(p for p in folder.glob(src.stem+".*") if p.suffix.lower() in exts)
            if existing.suffix.lower()==".dds":
                target=existing.with_suffix(".png")
                with Image.open(existing) as img: img.save(target)
                existing.unlink();files.pop(str(existing.relative_to(root)),None);remember(src,target)
        lic=src.with_name(src.name+".license")
        if lic.exists(): copy(lic,folder/lic.name)
# Compress opaque and alpha-bearing color maps offline (DXT1/5). Leave
# tiny UI sprites and unsupported non-POT images uncompressed. Keep source
# files until verification succeeds, then remove the redundant copy.
compressed_count=0
for src in sorted((root/"textures/lores").glob("*")):
    if src.suffix.lower() not in {".jpg",".jpeg",".png"}: continue
    if src.name.lower() in {n.lower() for n in model_refs}: continue
    if src.stem.lower()=="earth" or re.search(r'(?:normal|bump|spec|height)',src.stem,re.I): continue
    with Image.open(src) as im:
        w,h=im.size
        if min(w,h)<16 or w&(w-1) or h&(h-1): continue
        alpha=("A" in im.getbands() or "transparency" in im.info)
    out=src.with_suffix(".dds")
    codec="dxt5" if alpha else "dxt1"
    subprocess.run(["convert",str(src),"-define","dds:compression="+codec,"-define","dds:mipmaps="+str(int(math.log2(max(w,h)))),str(out)],check=True)
    raw=out.read_bytes()
    if raw[:4]!=b"DDS " or raw[84:88]!=codec.upper().encode() or struct.unpack_from("<II",raw,12)!=(h,w):
        raise ValueError("Bad DXT header "+str(out))
    levels=struct.unpack_from("<I",raw,28)[0]
    expected_levels=int(math.log2(max(w,h)))+1
    if levels!=expected_levels:
        raise ValueError("Incomplete offline mip chain "+str(out)+" "+str(levels))
    original=files.get(str(src.relative_to(root)))
    if original:
        remember(modern/original["source"],out)
        files.pop(str(src.relative_to(root)),None)
    src.unlink()
    compressed_count+=1
# Prevent loading of high-resolution/virtual textures, including legacy
# fallbacks. Remove bump/normal/specular map references from staged catalogs.
for tier in ("medres","hires"):
    folder=root/"textures"/tier
    if folder.exists(): shutil.rmtree(folder)
    folder.mkdir(parents=True)
for f in (root/"textures").rglob("*.ctx"): f.unlink()
for name in solar:
    f=root/"data"/name
    t=f.read_text()
    t=re.sub(r'(?m)^[ \t]*(?:BumpMap|NormalMap|SpecularTexture|CloudNormalMap)\s+"[^"\n]+"[^\n]*\n','',t)
    f.write_text(t)
    remember(modern/"data"/name,f)
print("Low-resolution GPU compressed textures:",compressed_count)
for src in (modern/"textures").iterdir():
    if src.is_file() and src.suffix.lower() in exts:
        resized(src,root/"textures"/src.name,2048)
    elif src.is_file() and src.name.endswith(".license"):
        copy(src,root/"textures"/src.name)
for src in (modern/"models").iterdir():
    if src.is_file() and (src.suffix.lower() in {".3ds",".cmod",".cms",".png"} or src.name.endswith(".license")):
        copy(src,root/"models"/src.name)
# Restore literal maps after all planetary staging and tier pruning.
for entry in restored_materials:
    dest=root/"textures/lores"/entry["name"]
    shutil.copy2(material_dir/entry["name"],dest)
    assert digest(dest)==entry["sha256"]
shutil.rmtree(material_dir)
# Use a new, literal filename so the wildcard resolver cannot select any
# modern DDS or same-stem material. Keep modern textures for other objects.
day=root/"textures/lores/earth-vita-day.png"
legacy_day.save(day)
with Image.open(day) as check:
    assert check.mode=="RGBA" and check.getchannel("A").getextrema()==(255,255)
    assert check.width<=1024 and check.height<=512
    assert ImageStat.Stat(check.convert("RGB")).stddev[0]>12
earth_report={"source":"Celestia 1.6.4/"+str(legacy_source.relative_to(root)),
              "source_sha256":legacy_sha,"output_sha256":digest(day),
              "dimensions":list(legacy_day.size),"format":"RGBA8 opaque"}
files[str(day.relative_to(root))]={"source":earth_report["source"],"sha256":digest(day)}
solar_file=root/"data/solarsys.ssc"
solar_text=solar_file.read_text()
solar_text,n=re.subn(r'(?m)^(\s*Texture\s+)"earth\.\*"\s*.write_text(json.dumps({"restored":restored_materials,"unresolved":missing_materials},indent=2))
print("B19 literal material maps restored:",len(restored_materials),"unresolved:",len(missing_materials))
# Retain modern source attribution and license texts in candidate package.
credit=root/"content-credits"; credit.mkdir(exist_ok=True)
for name in ["README","COPYING","LICENSE","LICENSE.md","LICENSES"]:
    src=modern/name
    if src.is_dir(): shutil.copytree(src,credit/name,dirs_exist_ok=True)
    elif src.is_file(): shutil.copy2(src,credit/name)
manifest={"content_commit":commit,"binary_stars":count,"source_binary_stars":source_count,"star_profile":profile,"magnitude_limit":8.0 if profile=="compact" else None,"full_stars_on_disk":"data/stars-full.dat","pruned_catalogs":pruned,"star_catalogs":stars,
          "solar_catalogs":solar,"deep_sky_catalogs":deep,"unit_adaptations":dict(conversions),
          "official_addons":{"names":list(addon_names),"files":addon_records,"hubble":"legacy-1.6.4 B22 lossless variant retained"},
          "textures":len(chosen),"dxt_textures":compressed_count,"model_materials":{"restored":restored_materials,"unresolved":missing_materials},"files":files,
          "limitations":["compact resident profile; full archive accessible on demand",
                         "legacy parser and renderer may ignore modern fields",
                         "unobserved surfaces may contain reconstructed or illustrative regions",
                         "no claim of full compatibility or physical Vita stability",
                         "stars.dat has CC BY-NC 3.0 IGO restrictions"]}
(root/"content-manifest.json").write_text(json.dumps(manifest,indent=2))
shutil.copy2(root/"content-manifest.json",report/"content-manifest.json")
if os.environ.get("VITA_DEEP_PROFILE","full")=="full" and pruned:
    raise ValueError("Unexpected pruned deep/solar catalogs")
print("Modern content:",len(stars),"STC,",len(solar),"SSC,",len(deep),"DSC,",len(chosen),"texture stems; unit adaptations",dict(conversions))
,r'\1"earth-vita-day.png"',solar_text)
assert n==1, "Unexpected Earth day texture selector"
solar_file.write_text(solar_text)
remember(modern/"data/solarsys.ssc",solar_file)
(report/"earth-day-verified.json").write_text(json.dumps(earth_report,indent=2))
shutil.copy2(day,report/"earth-day-source-preview.png")
print("EARTH_DAY verified legacy opaque RGBA8",earth_report)
(report/"model-materials.json").write_text(json.dumps({"restored":restored_materials,"unresolved":missing_materials},indent=2))
print("B19 literal material maps restored:",len(restored_materials),"unresolved:",len(missing_materials))
# Retain modern source attribution and license texts in candidate package.
credit=root/"content-credits"; credit.mkdir(exist_ok=True)
for name in ["README","COPYING","LICENSE","LICENSE.md","LICENSES"]:
    src=modern/name
    if src.is_dir(): shutil.copytree(src,credit/name,dirs_exist_ok=True)
    elif src.is_file(): shutil.copy2(src,credit/name)
manifest={"content_commit":commit,"binary_stars":count,"source_binary_stars":source_count,"star_profile":profile,"magnitude_limit":8.0 if profile=="compact" else None,"full_stars_on_disk":"data/stars-full.dat","pruned_catalogs":pruned,"star_catalogs":stars,
          "solar_catalogs":solar,"deep_sky_catalogs":deep,"unit_adaptations":dict(conversions),
          "official_addons":{"names":list(addon_names),"files":addon_records,"hubble":"legacy-1.6.4 B22 lossless variant retained"},
          "textures":len(chosen),"dxt_textures":compressed_count,"model_materials":{"restored":restored_materials,"unresolved":missing_materials},"files":files,
          "limitations":["compact resident profile; full archive accessible on demand",
                         "legacy parser and renderer may ignore modern fields",
                         "unobserved surfaces may contain reconstructed or illustrative regions",
                         "no claim of full compatibility or physical Vita stability",
                         "stars.dat has CC BY-NC 3.0 IGO restrictions"]}
(root/"content-manifest.json").write_text(json.dumps(manifest,indent=2))
shutil.copy2(root/"content-manifest.json",report/"content-manifest.json")
if os.environ.get("VITA_DEEP_PROFILE","full")=="full" and pruned:
    raise ValueError("Unexpected pruned deep/solar catalogs")
print("Modern content:",len(stars),"STC,",len(solar),"SSC,",len(deep),"DSC,",len(chosen),"texture stems; unit adaptations",dict(conversions))
