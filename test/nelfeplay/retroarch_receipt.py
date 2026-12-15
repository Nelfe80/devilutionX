#!/usr/bin/env python3
"""Isolated Windows/Linux RetroArch qualification; never replace an installed core."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import shutil
import subprocess

def digest(p):
    h=hashlib.sha256()
    with p.open("rb") as f:
        for b in iter(lambda:f.read(1024*1024),b""):h.update(b)
    return h.hexdigest()

def config_value(p):
    s=Path(p).resolve().as_posix()
    if any(c in s for c in ('"','\n','\r')):raise ValueError("unsupported config path")
    return '"'+s+'"'

def prepare(ra,core,content,output,library=None,pack=None,mode="diablo",world_config=None):
    ra,core,content,output=map(Path,(ra,core,content,output))
    if not all(p.is_file() for p in (ra,core,content)):raise ValueError("missing executable, core or content")
    if (library is None)!=(pack is None):raise ValueError("provide library and pack together")
    if mode not in ("diablo","haven"):raise ValueError("invalid mode")
    if library is not None and mode!="haven":raise ValueError("probe requires haven")
    if library is not None and (not Path(library).is_file() or not (Path(pack)/"manifest.json").is_file()):raise ValueError("invalid runtime inputs")
    if world_config is not None and (library is None or not Path(world_config).is_file()):raise ValueError("world config needs the runtime")
    output=output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    for d in ("core","content","system","saves","states","config","logs","screenshots","playlists","cache","cheats","remaps"):
        (output/d).mkdir()
    c=output/"core"/core.name; g=output/"content"/content.name
    shutil.copyfile(core,c);shutil.copyfile(content,g)
    opts=output/"config"/"core.opt"
    opts.write_text('devilutionx_nelfeplay_mode = "'+mode+'"\n'
                    'devilutionx_nelfeplay_netplay = "disabled"\n'
                    'devilutionx_nelfeplay_environment_probe = "'+("on" if library else "off")+'"\n',encoding="utf-8")
    inputs={"retroarch":digest(ra),"core":digest(c),"content":digest(g)}
    if library:
        root=output/"system"/"devilutionx"/"nelfeengine";root.mkdir(parents=True)
        name={"Windows":"nelfe_engine.dll","Darwin":"libnelfe_engine.dylib"}.get(platform.system(),"libnelfe_engine.so")
        shutil.copyfile(library,root/name);shutil.copytree(pack,root/"pack")
        inputs["engine"]=digest(root/name)
        inputs["pack_manifest"]=digest(root/"pack"/"manifest.json")
        if world_config:
            shutil.copyfile(world_config,root/"world.json")
            inputs["world_config"]=digest(root/"world.json")
    dirs={"system_directory":"system","savefile_directory":"saves","savestate_directory":"states",
          "core_options_path":"config/core.opt","log_dir":"logs","screenshot_directory":"screenshots",
          "playlist_directory":"playlists","cache_directory":"cache","cheat_database_path":"cheats",
          "input_remapping_directory":"remaps","rgui_config_directory":"config","libretro_directory":"core"}
    lines=[k+" = "+config_value(output/v) for k,v in dirs.items()]
    lines+=['config_save_on_exit = "false"','auto_overrides_enable = "false"','auto_remaps_enable = "false"',
            'auto_shaders_enable = "false"','game_specific_options = "false"','rewind_enable = "false"',
            'savestate_auto_save = "false"','savestate_auto_load = "false"','netplay_enable = "false"',
            'log_verbosity = "true"','log_to_file = "true"','libretro_log_level = "0"']
    cfg=output/"config"/"retroarch.cfg";cfg.write_text("\n".join(lines)+"\n",encoding="utf-8")
    cmd=[str(ra.resolve()),"--verbose","--config",str(cfg),"-L",str(c),str(g)]
    receipt={"schema":"nelfe.retroarch-receipt/1","platform":platform.platform(),"inputs_sha256":inputs,
             "mode":mode,"probe_requested":bool(library),"world_requested":bool(world_config),"command":cmd,"status":"prepared_not_run"}
    save(output,receipt)
    return output,receipt

def save(output,receipt):
    (output/"receipt.json").write_text(json.dumps(receipt,indent=2)+"\n",encoding="utf-8")

def run(output,receipt):
    with (output/"logs"/"console.txt").open("xb") as log:
        proc=subprocess.run(receipt["command"],cwd=output,stdout=log,stderr=subprocess.STDOUT,check=False)
    chunks=[]
    for p in (output/"logs").glob("*"):
        if p.is_file():
            with p.open("rb") as f:chunks.append(f.read(8*1024*1024).decode("utf-8","replace"))
    log="\n".join(chunks)
    receipt.update(exit_code=proc.returncode,probe_verified="NelfeEngine ABI 1: package verified (probe only)" in log,
                   probe_fallback="NelfeEngine probe unavailable" in log,
                   world_verified="NelfeEngine world extension 1: configured (probe only)" in log,status="ran_requires_visual_review")
    print("Review title/gameplay, controls, sound, 2D fallback, graceful quit, then annotate receipt.json.")
    save(output,receipt)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("retroarch","core","content","output"):parser.add_argument("--"+name,required=True,type=Path)
    parser.add_argument("--library",type=Path);parser.add_argument("--pack",type=Path)
    parser.add_argument("--world-config",type=Path)
    parser.add_argument("--mode",choices=("diablo","haven"),default="diablo")
    parser.add_argument("--launch",action="store_true",help="run the isolated instance; close it normally")
    a=parser.parse_args()
    output,receipt=prepare(a.retroarch,a.core,a.content,a.output,a.library,a.pack,a.mode,a.world_config)
    if a.launch:run(output,receipt)
    else:print("Prepared only:",output/"receipt.json")
if __name__=="__main__":main()
