#!/usr/bin/env python3
"""Production recorder under fatal signals and real desktop GL upload contracts."""
import argparse,os,subprocess,tempfile,importlib.util
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--egl-include',required=True);p.add_argument('--sdl-include',required=True);args=p.parse_args()
root=Path(__file__).resolve().parents[2]
flags=['-g','-O1','-fno-omit-frame-pointer','-fno-pie','-no-pie']
inc=[f'-I{root / p}' for p in ['ps5_port/shim','pc_port/PsyCross/include']]+[f'-I{args.egl_include}',f'-I{args.sdl_include}']
with tempfile.TemporaryDirectory(prefix='sh-r23-') as d:
    work=Path(d);exe=work/'recorder';trace=work/'trace.c'
    # The runtime signal layout remains the PS5 SDK's. Only the host harness
    # aliases its field to Linux's RIP; it does not validate the PS5 signal ABI.
    trace.write_text('#define _GNU_SOURCE\n#define mc_rip gregs[REG_RIP]\n'+(root/'ps5_port/src/ps5_trace.c').read_text())
    subprocess.run(['gcc',*flags,*inc,'-DSH_PS5_DISPLAY_WIDTH=1920','-DSH_PS5_DISPLAY_HEIGHT=1080','-DSH_PS5_DISPLAY_FPS=120',root/'ps5_port/tests/recorder.c',trace,root/'ps5_port/src/ps5_journal.c','-pthread','-Wl,--wrap=mmap','-o',exe],check=True)
    subprocess.run([exe,work],check=True)
    spec=importlib.util.spec_from_file_location('analyzer',root/'ps5_port/analyze_log.py')
    analyzer=importlib.util.module_from_spec(spec);spec.loader.exec_module(analyzer)
    killed=(work/'case2.log').read_text();records,bad=analyzer.journal(killed)
    assert len(records)==256 and bad==0 and records[-1][0]==301
    assert 'op=test-swap result=BEGIN' in records[-1][1]
    corrupted=killed.replace('op=test-swap','op=BADT-swap')
    assert analyzer.journal(corrupted)[1]==1
    assert 'Causa nao confirmada' in analyzer.report(killed)
    assert 'Sinal fatal capturado' in analyzer.report((work/'case1.log').read_text())
    assert 'Saida registrada' in analyzer.report((work/'case0.log').read_text())
    print('Analyzer: 256 ordered records survive SIGKILL; checksum rejects corruption; no invented cause')
    flags+=['-fsanitize=address,undefined']
    env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1')
    glad=work/'glad.o';exe=work/'volume'
    subprocess.run(['gcc',*flags,*inc,'-c',root/'pc_port/PsyCross/src/render/glad.c','-o',glad],check=True)
    subprocess.run(['g++',*flags,*inc,root/'ps5_port/tests/texture_volume.cpp',glad,'-l:libEGL.so.1','-ldl','-o',exe],check=True)
    subprocess.run([exe],env=env,check=True)
    exe=work/'gpu-diag'
    subprocess.run(['g++',*flags,*inc,root/'ps5_port/tests/gpu_diagnostics.cpp',glad,'-l:libEGL.so.1','-ldl','-o',exe],check=True)
    subprocess.run([exe],env=env,check=True)
