#!/usr/bin/env python3
"""Production recorder under fatal signals and real desktop GL upload contracts."""
import argparse,os,subprocess,tempfile,sys
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--egl-include',required=True);p.add_argument('--sdl-include',required=True);args=p.parse_args()
root=Path(__file__).resolve().parents[2]
flags=['-g','-O1','-fno-omit-frame-pointer','-fno-pie','-no-pie']
inc=[f'-I{root / p}' for p in ['ps5_port/shim','pc_port/PsyCross/include']]+[f'-I{args.egl_include}',f'-I{args.sdl_include}']
with tempfile.TemporaryDirectory(prefix='sh-r23-') as d:
    work=Path(d)
    subprocess.run([sys.executable,root/"ps5_port/tests/run_startup_checks.py"],check=True)
    flags+=['-fsanitize=address,undefined']
    env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1')
    glad=work/'glad.o';exe=work/'volume'
    subprocess.run(['gcc',*flags,*inc,'-c',root/'pc_port/PsyCross/src/render/glad.c','-o',glad],check=True)
    subprocess.run(['g++',*flags,*inc,root/'ps5_port/tests/texture_volume.cpp',glad,'-l:libEGL.so.1','-ldl','-o',exe],check=True)
    subprocess.run([exe],env=env,check=True)
    exe=work/'gpu-diag'
    subprocess.run(['g++',*flags,*inc,root/'ps5_port/tests/gpu_diagnostics.cpp',glad,'-l:libEGL.so.1','-ldl','-o',exe],check=True)
    subprocess.run([exe],env=env,check=True)
