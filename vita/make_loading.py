#!/usr/bin/env python3
"""Build lightweight background and localized loading-text atlas."""
import base64, io, pathlib, sys
from PIL import Image,ImageFont,ImageDraw
root=pathlib.Path(sys.argv[1])
src=pathlib.Path(__file__).with_name("loading-background.jpg.b64")
out=root/"loading"
out.mkdir(exist_ok=True)
im=Image.open(io.BytesIO(base64.b64decode(src.read_text()))).convert("RGB")
assert im.size==(480,272)
im.resize((512,512),Image.Resampling.LANCZOS).save(out/"background.png")
# Native pixel size, one atlas row per language, fixed anchor for dots.
font=ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",34)
atlas=Image.new("RGBA",(1024,512),(255,255,255,0))
d=ImageDraw.Draw(atlas)
labels=["Loading","Carregando","Cargando","Chargement","Caricamento","Laden"]
for row,label in enumerate(labels):
    left=(320-d.textlength(label+"...",font=font))/2
    for i in range(3):
        d.text((i*320+left,row*80+40),label+"."*(i+1),font=font,fill="white",anchor="lm")
atlas.save(out/"text.png")
# Raw pixels avoid a second decoder during startup, and PNG copies are not
# needed in the installed package.
for name,mode in [("background","RGB"),("text","RGBA")]:
    f=out/(name+".png")
    (out/(name+".raw")).write_bytes(Image.open(f).convert(mode).tobytes())
    f.unlink()
print("Loading artwork and 18 localized animation cells prepared")

# Fixed-cell text atlas for the native menus, including Latin-1 accents.
font=ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",22)
atlas=Image.new("RGBA",(512,512),(255,255,255,0))
d=ImageDraw.Draw(atlas)
for cp in range(32,256):
    if 127<=cp<160: continue
    x=(cp%16)*32
    y=(cp//16)*32
    d.text((x+2,y+3),chr(cp),font=font,fill="white")
(out/"menu-font.raw").write_bytes(atlas.tobytes())
