#!/usr/bin/env python3
"""Check actual host-presented screenshots, not emulated GL readback."""
from pathlib import Path
import sys
import numpy as np
from PIL import Image
report=Path(sys.argv[1])
def load(phase):
    with Image.open(report/f"voyager-{phase}.png") as im:
        return np.asarray(im.convert("RGB"),dtype=np.int16)
red,green=load("red"),load("green")
assert red.shape==green.shape, "Calibration screenshot dimensions changed"
mask=(red[:,:,0]>220)&(red[:,:,1]<35)&(red[:,:,2]<35)&(green[:,:,1]>220)&(green[:,:,0]<35)&(green[:,:,2]<35)
# Identify the calibrated game viewport; ignore emulator window decorations.
ys,xs=np.where(mask)
assert len(xs)>100000, "Presented red/green calibration not detected"
x0,x1,y0,y1=int(xs.min()),int(xs.max()+1),int(ys.min()),int(ys.max()+1)
w,h=x1-x0,y1-y0
assert w>=480 and h>=272 and 1.65<w/h<1.87, (x0,y0,w,h)
assert mask[y0:y1,x0:x1].mean()>.96, "Nonrectangular calibration region"
print(f"PASS host screenshot calibration viewport={x0},{y0},{w},{h}")
# Verify the actual toolbar presented on screen, not just loaded atlas bytes.
def roi(a,x,y,ww,hh):
    return a[y0+round(y*h/544):y0+round((y+hh)*h/544),x0+round(x*w/960):x0+round((x+ww)*w/960)]
a,b=load("overlay-object"),load("overlay-camera")
for mode,im in [("object",a),("camera",b)]:
    for i in range(5):
        tile=roi(im,896,120+66*i,42,40)
        white=(tile.min(axis=2)>170)
        count=int(white.sum())
        assert count>=max(10,round(20*(h/544)**2)),f"Missing Lucide icon {mode}/{i}: {count}"
    print("PASS Lucide five visible toolbar icons",mode)
aa,bb=roi(a,896,120,42,40),roi(b,896,120,42,40)
assert int((np.abs(aa-bb).sum(axis=2)>100).sum())>=max(12,round(30*(h/544)**2)), "Object and camera icon do not change"
print("PASS visible camera/object icon switch")
side=load("overlay-sidebar")
for i in range(8):
    tile=roi(side,565,126+42*i,30,28)
    assert int((tile.min(axis=2)>145).sum())>=max(6,round(10*(h/544)**2)),f"Missing sidebar icon {i}"
print("PASS sidebar icons")
# Compare the same central viewport region, with identical camera and epoch.
# Two visible captures must agree and both differ from the hidden control.
# Reject changing UI, accidental background transitions and single-pixel noise.
cx,cy=(x0+x1)//2,(y0+y1)//2
half=max(48,round(96*h/544))
def crop(phase):
    a=load(phase)
    assert a.shape==red.shape
    return a[cy-half:cy+half,cx-half:cx+half]
failures=[]
for i in (1,2):
    a,b,c=(crop(f"{i}-{phase}") for phase in ("visible","hidden","repeat"))
    d1=np.abs(a-b).sum(axis=2)
    d2=np.abs(c-b).sum(axis=2)
    drift=np.abs(a-c).sum(axis=2)
    changed=(d1>24)&(d2>24)&(drift<=24)&(a.max(axis=2)>24)&(c.max(axis=2)>24)
    count=int(changed.sum())
    full_a,full_b,full_c=(load(f"{i}-{phase}")[y0:y1,x0:x1] for phase in ("visible","hidden","repeat"))
    full_delta=(np.abs(full_a-full_b).sum(axis=2)>24)&(np.abs(full_c-full_b).sum(axis=2)>24)&(np.abs(full_a-full_c).sum(axis=2)<=24)
    print(f"Voyager {i} diagnostic full_view_changed={int(full_delta.sum())}",flush=True)
    threshold=max(64,round(128*(h/544)**2))
    unstable=int((drift>24).sum())
    # Require a region of actual coherent geometry instead of scattered noise.
    adjacent=changed[:-1,:-1]&changed[1:,:-1]&changed[:-1,1:]&changed[1:,1:]
    coherent=int(adjacent.sum())
    ok=count>=threshold and coherent>=max(16,threshold//8) and unstable<=max(64,count//4)
    print(f"{'PASS' if ok else 'FAIL'} Voyager visible geometry {i} changed={count} coherent={coherent} unstable={unstable} threshold={threshold}",flush=True)
    Image.fromarray((changed*255).astype(np.uint8)).save(report/f"voyager-{i}-difference.png")
    if not ok: failures.append(i)
assert not failures, f"No reproducibly visible geometry: {failures}"
