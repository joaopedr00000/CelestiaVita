#!/usr/bin/env python3
"""Stage current official CelestiaContent for the 1.6.4 Vita engine.
A candidate, not proof of compatibility. Fail on unknown unit syntax.
Preserve source provenance; never synthesize a surface or an orbit.
"""
import hashlib, json, pathlib, re, shutil, struct, sys, subprocess, math, os
from collections import Counter
from PIL import Image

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
for i,(ident,x,y,z,absolute,spectral) in enumerate(struct.iter_unpack("<IfffhH",records)):
    distance=math.sqrt(x*x+y*y+z*z)
    apparent=absolute/256.0+5*math.log10(max(distance,1e-9)/32.61563777167433)
    if profile=="full" or ident<=120404 or ident in required_ids or apparent<=8.0:
        kept.append((ident,i))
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

# Official textures use the same equirectangular orientation as their new
# catalog definitions. Keep alpha and original color channels; no contrast,
# saturation, gamma or AI changes. Cap dimensions to 2048 (lores 1024).
exts={".jpg",".jpeg",".png",".dds"}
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
    for tier,cap in [("lores",1024),("medres",2048),("hires",2048)]:
        folder=root/"textures"/tier
        # Avoid wildcard selection finding stale legacy texture with same stem.
        for old in folder.glob(src.stem+".*"):
            if old.suffix.lower() in exts: old.unlink()
        resized(src,folder/src.name,cap)
        lic=src.with_name(src.name+".license")
        if lic.exists(): copy(lic,folder/lic.name)
for src in (modern/"textures").iterdir():
    if src.is_file() and src.suffix.lower() in exts:
        resized(src,root/"textures"/src.name,2048)
    elif src.is_file() and src.name.endswith(".license"):
        copy(src,root/"textures"/src.name)
for src in (modern/"models").iterdir():
    if src.is_file() and (src.suffix.lower() in {".3ds",".cmod",".cms",".png"} or src.name.endswith(".license")):
        copy(src,root/"models"/src.name)
# Retain modern source attribution and license texts in candidate package.
credit=root/"content-credits"; credit.mkdir(exist_ok=True)
for name in ["README","COPYING","LICENSE","LICENSES"]:
    src=modern/name
    if src.is_dir(): shutil.copytree(src,credit/name,dirs_exist_ok=True)
    elif src.is_file(): shutil.copy2(src,credit/name)
manifest={"content_commit":commit,"binary_stars":count,"source_binary_stars":source_count,"star_profile":profile,"magnitude_limit":8.0,"star_catalogs":stars,
          "solar_catalogs":solar,"deep_sky_catalogs":deep,"unit_adaptations":dict(conversions),
          "textures":len(chosen),"files":files,
          "limitations":["compact profile omits faint unnamed stars not referenced by catalogs",
                         "legacy parser and renderer may ignore modern fields",
                         "unobserved surfaces may contain reconstructed or illustrative regions",
                         "no claim of full compatibility or physical Vita stability",
                         "stars.dat has CC BY-NC 3.0 IGO restrictions"]}
(root/"content-manifest.json").write_text(json.dumps(manifest,indent=2))
shutil.copy2(root/"content-manifest.json",report/"content-manifest.json")
print("Modern content:",len(stars),"STC,",len(solar),"SSC,",len(deep),"DSC,",len(chosen),"texture stems; unit adaptations",dict(conversions))
