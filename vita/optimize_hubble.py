#!/usr/bin/env python3
"""Lossless offline batching for the pinned, opaque binary Hubble CMOD.

Reject unexpected layouts, transparency, textures or unknown tokens rather
than silently modifying the asset. Preserve every vertex byte and every
oriented triangle (including degenerate strip triangles).
"""
import collections
import hashlib
import json
import pathlib
import struct
import sys

HEADER=b"#celmodel_binary"
FORMATS=(4,8,12,16,4)
LAYOUT=((0,2),(3,2))
def pack16(v): return struct.pack("<H",v)
def pack32(v): return struct.pack("<I",v)

def parse(raw):
    assert raw[:16]==HEADER
    pos=16
    def take(n):
        nonlocal pos
        assert n>=0 and pos+n<=len(raw), "Truncated CMOD"
        v=raw[pos:pos+n];pos+=n;return v
    def u16(): return struct.unpack("<H",take(2))[0]
    def u32(): return struct.unpack("<I",take(4))[0]
    mats=[];vertices=bytearray();groups=[];meshes=0
    while pos<len(raw):
        start=pos;t=u16()
        if t==1001:
            assert meshes==0
            while True:
                t=u16()
                if t==1002: break
                if t==1015:
                    assert u16()==0, "Non-normal blend"
                elif t in (1003,1004,1014):
                    assert u16()==7;take(12)
                elif t in (1005,1006):
                    assert u16()==1
                    value=struct.unpack("<f",take(4))[0]
                    if t==1006: assert value==1.0, "Translucent material"
                else: raise ValueError("Unsupported material token "+str(t))
            mats.append(raw[start:pos])
        elif t==1009:
            assert u16()==1011
            layout=[]
            while True:
                t=u16()
                if t==1012: break
                layout.append((t,u16()))
            assert tuple(layout)==LAYOUT, "Unexpected Hubble vertex layout"
            stride=sum(FORMATS[f] for _,f in layout)
            assert u16()==1013
            count=u32();base=len(vertices)//stride
            vertices.extend(take(count*stride));meshes+=1
            while True:
                t=u16()
                if t==1010: break
                assert t in (0,1,2), "Unsupported primitive"
                material,n=u32(),u32()
                assert material<len(mats) and n>=3
                ids=struct.unpack("<%dI"%n,take(n*4))
                assert max(ids)<count
                groups.append((t,material,tuple(i+base for i in ids)))
        else: raise ValueError("Unexpected CMOD token "+str(t))
    assert mats and groups
    return mats,bytes(vertices),groups,meshes

def triangles(kind,ids):
    if kind==0:
        assert len(ids)%3==0
        yield from (ids[i:i+3] for i in range(0,len(ids),3))
    elif kind==1:
        for i in range(len(ids)-2):
            a,b,c=ids[i:i+3]
            yield (b,a,c) if i&1 else (a,b,c)
    else:
        for i in range(1,len(ids)-1): yield (ids[0],ids[i],ids[i+1])

def signature(mats,groups,ceiling=False):
    return collections.Counter((b"" if ceiling else mats[m],tri)
        for kind,m,ids in groups for tri in triangles(kind,ids))

def optimize(raw,ceiling=False):
    mats,verts,groups,meshes=parse(raw)
    assert len(verts)%24==0 and len(verts)//24<=65535
    # A single mesh with all original vertex records in original order.
    # Only opaque untextured materials are accepted by the parser.
    distinct=list(dict.fromkeys(mats))
    if ceiling: distinct=distinct[:1]
    buckets=collections.defaultdict(list)
    for kind,m,ids in groups:
        key=0 if ceiling else distinct.index(mats[m])
        for tri in triangles(kind,ids): buckets[key].extend(tri)
    out=bytearray(HEADER+b"".join(distinct))
    out.extend(pack16(1009)+pack16(1011))
    for sem,fmt in LAYOUT: out.extend(pack16(sem)+pack16(fmt))
    out.extend(pack16(1012)+pack16(1013)+pack32(len(verts)//24)+verts)
    for material,ids in sorted(buckets.items()):
        # All chunks are complete triangles, with 16-bit-addressable vertices.
        for start in range(0,len(ids),60000):
            chunk=ids[start:start+60000]
            out.extend(pack16(0)+pack32(material)+pack32(len(chunk)))
            out.extend(struct.pack("<%dI"%len(chunk),*chunk))
    out.extend(pack16(1010))
    result=bytes(out)
    after_mats,after_verts,after_groups,after_meshes=parse(result)
    assert after_verts==verts, "Vertex bytes changed"
    before=signature(mats,groups,ceiling)
    after=signature(after_mats,after_groups,ceiling)
    assert before==after, "Oriented triangle/material multiset changed"
    assert after_meshes==1 and len(after_groups)<len(groups)
    info={"meshes_before":meshes,"meshes_after":after_meshes,
          "groups_before":len(groups),"groups_after":len(after_groups),
          "materials_before":len(mats),"materials_after":len(after_mats),
          "vertices":len(verts)//24,"triangles":sum(before.values()),
          "nondegenerate_triangles":sum(n for (_,t),n in before.items() if len(set(t))==3),
          "vertex_sha256":hashlib.sha256(verts).hexdigest(),
          "sha256":hashlib.sha256(result).hexdigest()}
    return result,info

def main(root,report):
    root=pathlib.Path(root);report=pathlib.Path(report)
    model=root/"extras-standard/hubble/models/hubble.cmod"
    original=model.read_bytes()
    optimized,info=optimize(original)
    ceiling,ceiling_info=optimize(original,True)
    assert info["groups_before"]==3045 and info["vertices"]==22177
    assert info["groups_after"]<=30 and ceiling_info["groups_after"]<=2
    files={model.name:optimized,"hubble-original.cmod":original,"hubble-ceiling.cmod":ceiling}
    for name,data in files.items(): (model.parent/name).write_bytes(data)
    manifest={"normal":info,"ceiling":ceiling_info,
              "files":{str((model.parent/name).relative_to(root)):hashlib.sha256(data).hexdigest() for name,data in files.items()}}
    report.mkdir(parents=True,exist_ok=True)
    (report/"hubble-offline.json").write_text(json.dumps(manifest,indent=2))
    (root/"content-credits/hubble-offline.json").write_text(json.dumps(manifest,indent=2))
    print("HUBBLE_OFFLINE",json.dumps(manifest,sort_keys=True))
if __name__=="__main__": main(*sys.argv[1:])
