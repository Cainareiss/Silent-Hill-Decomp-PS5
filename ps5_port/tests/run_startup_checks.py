#!/usr/bin/env python3
"""Test the PS5 startup contract on Linux without the SDK or OpenGL headers."""
import importlib.util,subprocess,tempfile
from pathlib import Path

root=Path(__file__).resolve().parents[2]
flags=['-g','-O1','-fno-omit-frame-pointer','-fno-pie','-no-pie']
inc=['-I'+str(root/'ps5_port/shim')]
with tempfile.TemporaryDirectory(prefix='sh-startup-') as d:
    work=Path(d);exe=work/'recorder';trace=work/'trace.c'
    # The runtime signal layout remains the PS5 SDK's. Only the host harness
    # aliases its field to Linux's RIP; it does not validate the PS5 signal ABI.
    trace.write_text('#define _GNU_SOURCE\n#define mc_rip gregs[REG_RIP]\n'+(root/'ps5_port/src/ps5_trace.c').read_text())
    subprocess.run(['gcc',*flags,*inc,'-DSH_PS5_DISPLAY_WIDTH=1920','-DSH_PS5_DISPLAY_HEIGHT=1080','-DSH_PS5_DISPLAY_FPS=120',root/'ps5_port/tests/recorder.c',trace,root/'ps5_port/src/ps5_journal.c','-pthread','-o',exe],check=True)
    undefined=subprocess.check_output(["nm","-u",exe],text=True)
    for symbol in ("msync","mmap","munmap","freopen"):
        assert symbol not in {l.split()[-1].split("@")[0] for l in undefined.splitlines() if l.strip()}, symbol
    subprocess.run([exe,work],check=True,timeout=20)
    subprocess.run(["gcc",*flags,*inc,"-D__PROSPERO__",root/"ps5_port/tests/entry_order.c","-o",work/"entry"],check=True)
    subprocess.run([work/"entry"],check=True,timeout=5)
    spec=importlib.util.spec_from_file_location('analyzer',root/'ps5_port/analyze_log.py')
    analyzer=importlib.util.module_from_spec(spec);spec.loader.exec_module(analyzer)
    killed=(work/'case2.log').read_text();records,bad=analyzer.journal(killed)
    assert len(records)==256 and bad==0 and records[-1][0]==301
    assert 'op=test-swap result=BEGIN' in records[-1][1]
    for case in (0,1,5,7):
        rows,broken=analyzer.journal((work/f"case{case}.log").read_text())
        assert len(rows)==256 and not broken and rows[-1][0]==(301 if case==1 else 302)
    for case in (3,6):
        assert not analyzer.journal((work/f"case{case}.log").read_text())[0]
    corrupted=killed.replace('op=test-swap','op=BADT-swap')
    assert analyzer.journal(corrupted)[1]==1
    assert 'Causa nao confirmada' in analyzer.report(killed)
    assert 'Sinal fatal capturado' in analyzer.report((work/'case1.log').read_text())
    assert 'Saida registrada' in analyzer.report((work/'case0.log').read_text())
    print('Analyzer: 256 ordered records survive SIGKILL; checksum rejects corruption; no invented cause')
