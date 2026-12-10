#!/usr/bin/env python3
"""Compile the original Celestia message catalogs plus all Vita menu strings."""
import gettext, json, pathlib, subprocess, sys, tempfile, re
root,out=map(pathlib.Path,sys.argv[1:])
menu=json.loads(pathlib.Path(__file__).with_name("menu_locale.json").read_text())
ui=(pathlib.Path(__file__).with_name("navigation_ui.cpp")).read_text()
pt=dict(re.findall(r'tr\("([^"]*)","([^"]*)"\)',ui))
assert set(pt)==set(menu), "Native menu translation coverage mismatch"
def lit(s):
    # UTF-8 source, escaped quotes and newlines.
    return json.dumps(s,ensure_ascii=False)
lines=["#pragma once","struct VitaMessage {const char* key;const char* value;};"]
with tempfile.TemporaryDirectory() as tmp:
    for i,lang in enumerate(["pt_BR","es","fr","it","de"],1):
        mo=pathlib.Path(tmp)/(lang+".mo")
        subprocess.run(["msgfmt","--check-format","-o",str(mo),str(root/"po"/(lang+".po"))],check=True)
        with mo.open("rb") as f: cat=gettext.GNUTranslations(f)._catalog
        table={k:v for k,v in cat.items() if isinstance(k,str) and k and isinstance(v,str) and v}
        table.update({k:pt[k] if i==1 else menu[k][i-2] for k in menu})
        lines.append("static const VitaMessage vitaMessages%d[]={"%i)
        for k,v in sorted(table.items(),key=lambda x:x[0].encode("utf-8")):
            lines.append("{"+lit(k)+","+lit(v)+"},")
        lines.append("};")
        print(lang,len(table),"engine and native messages")
out.write_text("\n".join(lines)+"\n",encoding="utf-8")
