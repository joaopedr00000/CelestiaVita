#!/usr/bin/env python3
"""Rasterize official Lucide 0.468.0 SVGs into a small Vita RGBA atlas."""
import io, json, pathlib, sys
import cairosvg
from PIL import Image
root, source = map(pathlib.Path, sys.argv[1:3])
out=root/"loading"
out.mkdir(exist_ok=True)
names=["box","video","info","search","menu","x","settings","share","house","navigation","clock","file-text","gauge","globe","star","calendar-days","folder","download","newspaper","message-square","circle-help","log-out","crosshair","bookmark","play","pause","chevron-left","chevron-right","circle-dot","orbit","external-link","check"]
atlas=Image.new("RGBA",(512,256),(255,255,255,0))
for i,name in enumerate(names):
    svg=(source/"icons"/(name+".svg")).read_text().replace("currentColor","#ffffff")
    png=cairosvg.svg2png(bytestring=svg.encode(),output_width=48,output_height=48)
    tile=Image.open(io.BytesIO(png)).convert("RGBA")
    assert tile.getchannel("A").getbbox(), name
    atlas.paste(tile,((i%8)*64+8,(i//8)*64+8))
(out/"menu-icons.raw").write_bytes(atlas.tobytes())
(out/"lucide-LICENSE.txt").write_text((source/"LICENSE").read_text())
print("LUCIDE atlas verified",len(names),"icons",len(atlas.tobytes()),"bytes")
