#!/usr/bin/env python3
"""Stage NASA geometry and JPL Horizons sampled ephemerides for the twins.
No invented trajectories. Fail on network, format or geometry validation errors.
"""
import csv
import hashlib
import io
import json
import math
from pathlib import Path
import sys
import struct
import subprocess
import tempfile
import time
import urllib.parse
import urllib.request
import numpy as np
import trimesh

root, report = map(Path, sys.argv[1:3])
out = root / "extras-standard" / "voyager"
for directory in ("models", "data", "textures/lores"):
    (out / directory).mkdir(parents=True, exist_ok=True)
report.mkdir(parents=True, exist_ok=True)
revision = "11ebb4ee043715aefbba6aeec8a61746fad67fa7"
blob = "bb997a2f539b54574d6e24a8123855ecc83748ac"
source = "https://raw.githubusercontent.com/nasa/NASA-3D-Resources/" + revision + "/" + urllib.parse.quote("3D Models/Voyager Probe (B)/Voyager Probe (B).glb")
def fetch(url):
    for attempt in range(3):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent":"CelestiaVita-build/0.24"}), timeout=75) as response:
                data = response.read(25_000_001)
            if not data or len(data)>25_000_000: raise ValueError("Invalid source length")
            return data
        except Exception:
            if attempt==2: raise
            time.sleep(2*(attempt+1))
raw = fetch(source)
assert hashlib.sha1(b"blob "+str(len(raw)).encode()+b"\0"+raw).hexdigest()==blob
assert raw[:4]==b"glTF"
# Decode KHR_draco_mesh_compression before handing data to trimesh.
# Some trimesh releases read placeholder accessors and silently flatten meshes.
with tempfile.TemporaryDirectory(prefix="voyager-draco-") as tmp:
    src = Path(tmp) / "source.glb"
    dst = Path(tmp) / "decoded.glb"
    src.write_bytes(raw)
    decoder = Path("work/draco/decode.mjs").resolve()
    subprocess.run(["node", str(decoder), str(src), str(dst)], check=True)
    decoded = dst.read_bytes()
    assert decoded[:4] == b"glTF"
    scene = trimesh.load(io.BytesIO(decoded), file_type="glb", force="scene", process=False)
meshes=[]
for node in scene.graph.nodes_geometry:
    transform, name=scene.graph[node]
    mesh=scene.geometry[name].copy()
    mesh.apply_transform(transform)
    if len(mesh.faces): meshes.append(mesh)
assert meshes, "No NASA model geometry"
# Check decoded geometry against the actual 3-D bounds in the GLB.
# Model B's nodes use uniform scales; none has a degenerate transform.
all_vertices=np.concatenate([np.asarray(mesh.vertices,dtype=np.float64) for mesh in meshes])
lo=all_vertices.min(axis=0); hi=all_vertices.max(axis=0); span=hi-lo
expected=np.array([7.7522,11.0376,16.9091])
assert np.allclose(span,expected,rtol=.015,atol=.03), f"Draco decoded bounds mismatch: {span}, expected {expected}"
center=(lo+hi)*.5
unit_scale=2.0/span.max()
normalized_span=span*unit_scale
print("VOYAGER decoded model bounds",span.tolist(),"normalized",normalized_span.tolist(),flush=True)
# Binary CMOD avoids decimal token conversion in the legacy ARM loader.
materials=[]; groups=[]; triangle_count=0
binary_materials=[]; binary_meshes=[]
def token(*values): return struct.pack("<"+"h"*len(values),*values)
def u32(*values): return struct.pack("<"+"I"*len(values),*values)
def flt(*values): return struct.pack("<"+"f"*len(values),*values)
def string(value):
    data=value.encode("utf-8")
    return token(5,len(data))+data
for i, mesh in enumerate(meshes):
    visual=mesh.visual
    material=getattr(visual,"material",None)
    rgba=getattr(material,"baseColorFactor",None)
    if rgba is None: rgba=getattr(material,"diffuse",None)
    if rgba is None: rgba=[200,200,200,255]
    rgba=np.asarray(rgba,dtype=float).reshape(-1)
    if np.max(rgba)>1: rgba=rgba/255.0
    rgba=np.clip(rgba,0,1)
    # glTF OPAQUE means ignore texture and factor alpha. Celestia otherwise
    # puts RGBA materials into a blended pass with depth writes disabled.
    alpha_mode=getattr(material,"alphaMode",None) or "OPAQUE"
    if alpha_mode=="OPAQUE" and len(rgba)>=4: rgba[3]=1.0
    image=getattr(material,"baseColorTexture",None)
    if image is None: image=getattr(material,"image",None)
    uv=getattr(visual,"uv",None)
    uv=np.asarray(uv) if uv is not None else None
    textured=image is not None and uv is not None and uv.shape==(len(mesh.vertices),2)
    mat=["material","diffuse "+" ".join(f"{x:.7g}" for x in rgba[:3])]
    binary=token(1001,1003,7)+flt(*rgba[:3])
    if len(rgba)>=4 and rgba[3]<1: binary+=token(1006,1)+flt(rgba[3])
    if len(rgba)>=4 and rgba[3]<1: mat.append(f"opacity {rgba[3]:.7g}")
    if textured:
        name=f"voyager_{i}.png"
        image=image.convert("RGB" if alpha_mode=="OPAQUE" else "RGBA")
        image.thumbnail((1024,1024))
        image.save(out/"textures/lores"/name)
        mat.append('texture0 "'+name+'"')
        binary+=token(1007,0)+string(name)
    mat.append("end_material")
    materials.append("\n".join(mat))
    binary_materials.append(binary+token(1002))
    vertices=np.asarray(mesh.vertices); normals=np.asarray(mesh.vertex_normals)
    assert np.isfinite(vertices).all() and np.isfinite(normals).all()
    faces=np.asarray(mesh.faces)
    assert faces.ndim==2 and faces.shape[1]==3 and faces.min()>=0 and faces.max()<len(vertices)
    # 16-bit Vita index compatibility without removing any triangles.
    for offset in range(0,len(faces),20000):
        batch=faces[offset:offset+20000]
        unique, inverse=np.unique(batch.reshape(-1),return_inverse=True)
        assert len(unique)<=60000
        arr=np.column_stack((vertices[unique],normals[unique],uv[unique] if textured else np.empty((len(unique),0))))
        assert np.isfinite(arr).all()
        # Exact original positions; the engine applies one uniform normalization.
        payload=arr.astype("<f4").tobytes()
        desc=token(1009,1011,0,2,3,2)+(token(5,1) if textured else b"")+token(1012,1013)
        binary_meshes.append(desc+u32(len(unique))+payload+token(0)+u32(i,len(inverse))+inverse.astype("<u4").tobytes()+token(1010))
        text=["mesh","vertexdesc","position f3","normal f3"]
        if textured: text.append("texcoord0 f2")
        text.extend(["end_vertexdesc",f"vertices {len(unique)}"])
        text.extend(" ".join(f"{x:.9g}" for x in line) for line in arr)
        text.append(f"trilist {i} {len(inverse)}")
        text.extend(" ".join(str(x) for x in inverse[j:j+24]) for j in range(0,len(inverse),24))
        text.append("end_mesh")
        groups.append("\n".join(text))
        triangle_count+=len(batch)
assert triangle_count==sum(len(x.faces) for x in meshes) and triangle_count>100
(out/"models/voyager.cmod").write_bytes(b"#celmodel_binary"+b"".join(binary_materials+binary_meshes))
# Save independent evidence of the decoded source geometry for comparison
# with the runtime bounds (do not package a duplicate model).
(report/"voyager-bounds.json").write_text(json.dumps({"minimum":lo.tolist(),"maximum":hi.tolist(),"span":span.tolist(),"normalized_span":normalized_span.tolist(),"triangles":triangle_count},indent=2))

def vectors(code, start, stop, step):
    params={"format":"text","COMMAND":code,"OBJ_DATA":"NO","MAKE_EPHEM":"YES",
        "EPHEM_TYPE":"VECTORS","CENTER":"500@10","REF_PLANE":"ECLIPTIC",
        "REF_SYSTEM":"ICRF","VEC_CORR":"NONE","OUT_UNITS":"KM-S",
        "CSV_FORMAT":"YES","VEC_TABLE":"2","START_TIME":start,"STOP_TIME":stop,"STEP_SIZE":step}
    url="https://ssd.jpl.nasa.gov/api/horizons.api?"+urllib.parse.urlencode({k:("'"+v+"'" if k!="format" else v) for k,v in params.items()})
    response=fetch(url).decode("utf-8")
    assert "$$SOE" in response and "$$EOE" in response, response[:3000]
    assert "KM-S" in response and "Ecliptic of J2000" in response, "Unexpected ephemeris units/frame"
    rows=[]
    for line in csv.reader(response.split("$$SOE",1)[1].split("$$EOE",1)[0].splitlines()):
        if not line or not line[0].strip(): continue
        vals=[float(line[0])]+[float(x) for x in line[2:8]]
        assert len(vals)==7 and all(math.isfinite(x) for x in vals)
        # Celestia XYZV uses km and km/s, J2000 ecliptic coordinates.
        rows.append(vals)
    assert len(rows)>100 and all(a[0]<b[0] for a,b in zip(rows,rows[1:]))
    return rows, url, hashlib.sha256(response.encode()).hexdigest()

catalog=[]; evidence={}
for number,code,start in [(1,"-31","1977-09-06"),(2,"-32","1977-08-21")]:
    first,u1,h1=vectors(code,start,"1990-01-01","1 d")
    last,u2,h2=vectors(code,"1990-01-01","2028-01-01","10 d")
    bydate={v[0]:v for v in first+last}
    rows=[bydate[k] for k in sorted(bydate)]
    assert rows[0][0]<2444000 and rows[-1][0]>2461400, "Insufficient Voyager coverage"
    filename=f"voyager{number}.xyzv"
    (out/"data"/filename).write_text("\n".join(" ".join(f"{x:.16g}" for x in row) for row in rows)+"\n")
    catalog.append(f'''"Voyager {number}:Voyager-{number}" "Sol"
{{
    Class "spacecraft"
    Mesh "voyager.cmod"
    Radius 0.007
    Beginning {rows[0][0]:.8f}
    Ending {rows[-1][0]:.8f}
    OrbitFrame {{ EclipticJ2000 {{ Center "Sol" }} }}
    SampledTrajectory {{ Source "{filename}" DoublePrecision true Interpolation "cubic" }}
    FixedRotation {{ }}
    InfoURL "https://science.nasa.gov/mission/voyager-{number}/"
}}''')
    evidence[str(number)]={"samples":len(rows),"first_jd_tdb":rows[0][0],"last_jd_tdb":rows[-1][0],"queries":[u1,u2],"response_sha256":[h1,h2]}
(out/"voyager.ssc").write_text("\n\n".join(catalog)+"\n")
(out/"CREDITS.txt").write_text("Geometry: NASA/Michael D. Carbajal, Voyager Probe (B).\nNASA 3D Resources: https://github.com/nasa/NASA-3D-Resources\nUsage: https://www.nasa.gov/nasa-brand-center/images-and-media\nConverted to legacy Celestia CMOD; no NASA endorsement.\nPositions: NASA/JPL Horizons; sampled heliocentric J2000 ecliptic vectors.\nVisual radius estimated for model scale; attitude fixed, not telemetry.\nDaily early mission samples do not reproduce closest flybys exactly.\nFuture ephemerides are predictions, not observations.\n")
manifest={"source":source,"source_git_blob":blob,"triangles":triangle_count,"meshes":len(meshes),"source_span":span.tolist(),"normalized_span":normalized_span.tolist(),"format":"binary-cmod","trajectories":evidence,
          "files":{str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(out.rglob("*")) if p.is_file()}}
(root/"content-credits"/"voyager.json").write_text(json.dumps(manifest,indent=2))
(report/"voyager.json").write_text(json.dumps(manifest,indent=2))
print("VOYAGER import verified:",triangle_count,"triangles",len(evidence),"trajectories")
