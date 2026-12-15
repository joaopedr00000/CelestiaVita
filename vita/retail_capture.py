#!/usr/bin/env python3
"""Collect evidence from a user-paired vita-agent-use console; never install plugins."""
import argparse
import json
import pathlib
import subprocess
import sys
import time
from PIL import Image

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--agent",type=pathlib.Path,required=True,help="path to client/vita_agent.py")
    p.add_argument("--output",type=pathlib.Path,required=True)
    p.add_argument("--frames",type=int,default=1,choices=range(1,61))
    p.add_argument("--interval",type=float,default=0.25)
    a=p.parse_args()
    if a.interval<0: p.error("interval must be nonnegative")
    a.output.mkdir(parents=True,exist_ok=False)
    def call(*args):
        result=subprocess.run([sys.executable,str(a.agent.resolve()),*map(str,args)],
                              check=True,capture_output=True,text=True)
        rows=[json.loads(line) for line in result.stdout.splitlines() if line.strip()]
        if not rows or rows[-1].get("status")!="ok":
            raise RuntimeError(f"agent operation failed: {rows[-1] if rows else 'no response'}")
        return rows[-1]
    snapshot=call("system","snapshot")
    (a.output/"snapshot.json").write_text(json.dumps(snapshot,indent=2))
    frames=[]
    timestamps=[]
    for i in range(a.frames):
        before=time.monotonic()
        reply=call("screen","capture","--output",a.output/f"frame-{i:03d}.png")
        data=reply.get("result",{})
        source=pathlib.Path(data["file"])
        if not source.is_file(): raise RuntimeError("capture returned no file")
        with Image.open(source) as im:
            if im.size!=(960,544): raise RuntimeError(f"unexpected framebuffer size {im.size}")
            frame=im.convert("RGB")
            frame.save(a.output/f"capture-{i:03d}.png")
            frames.append(frame)
        timestamps.append(before)
        (a.output/f"frame-{i:03d}.json").write_text(json.dumps(reply,indent=2))
        if i+1<a.frames: time.sleep(a.interval)
    if len(frames)>1:
        delays=[max(20,round((y-x)*1000)) for x,y in zip(timestamps,timestamps[1:])]
        delays.append(delays[-1])
        frames[0].save(a.output/"motion.gif",save_all=True,append_images=frames[1:],duration=delays,loop=0)
    # Live read is explicitly requested: not a crash dump or atomic log snapshot.
    result=call("fs","download","ux0:data/CelestiaVita/port.log",a.output/"port.log","--live")
    (a.output/"log-download.json").write_text(json.dumps(result,indent=2))
    print("Evidence collected; no FPS or bottleneck claims inferred from capture cadence.")

if __name__=="__main__": main()
