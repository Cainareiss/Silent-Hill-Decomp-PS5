#!/usr/bin/env python3
"""Regressions from the r21 hardware report; not a PS5 hardware run."""
import argparse, os, subprocess, tempfile
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--egl-include',required=True);p.add_argument('--sdl-include',required=True)
p.add_argument('--renderer',type=Path);args=p.parse_args()
root=Path(__file__).resolve().parents[2]
def function(text,name):
    start=text.index(name);start=text.rfind('\n',0,start)+1
    brace=text.index('{',start);depth=1;end=brace+1
    while depth:
        depth += (text[end]=='{')-(text[end]=='}');end+=1
    return text[start:end]+'\n'
env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1')
flags=['-g','-O1','-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie']
with tempfile.TemporaryDirectory(prefix='sh-r22-') as td:
    work=Path(td)
    renderer=(args.renderer or root/'pc_port/PsyCross/src/render/PsyX_render.cpp').read_text()
    (work/'vertex_binding.inc').write_text(function(renderer,'void GR_BindVertexBuffer()'))
    includes=[f'-I{v}' for v in [work,root/'pc_port/PsyCross/include',root/'ps5_port/shim',args.egl_include,args.sdl_include]]
    glad=work/'glad.o'
    subprocess.run(['gcc',*flags,*includes,'-c',root/'pc_port/PsyCross/src/render/glad.c','-o',glad],check=True)
    exe=work/'vertex-test'
    subprocess.run(['g++',*flags,*includes,root/'ps5_port/tests/vertex_binding.cpp',glad,'-l:libEGL.so.1','-ldl','-o',exe],check=True)
    subprocess.run([exe],env=env,check=True)
    if args.renderer: raise SystemExit(0)
    config=(root/'pc_port/src/pc_config.c').read_text()
    names=['static void TrimWhitespace(', 'static char** PcConfig_ReadLines(', 'static void PcConfig_FreeLines(', 'void PcConfig_SaveKeyValues(']
    (work/'config_save.inc').write_text(''.join(function(config,n) for n in names))
    for name in ['config_save.c','display_selection.c']:
        exe=work/Path(name).stem
        subprocess.run(['gcc',*flags,*includes,'-DSH_PS5_DISPLAY_WIDTH=1920','-DSH_PS5_DISPLAY_HEIGHT=1080','-DSH_PS5_DISPLAY_FPS=120',root/'ps5_port/tests'/name,'-o',exe],check=True)
        subprocess.run([exe],env=env,check=True)
