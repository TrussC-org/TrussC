#!/usr/bin/env python3
"""Compile/link/run small probes against already-built production archives.
Run through tcbuild.sh, called by validate.py before it removes build objects.
"""
import json, shlex, subprocess, time
from pathlib import Path

def probe(m,tree,build,label,kind,rows):
    # tcGlobal's compile options give matching SOKOL/platform flags without
    # the app's hot-reload defines or PCH flags.
    db=json.loads((build/'compile_commands.json').read_text())
    entry=next(x for x in db if x['file'].endswith('/tcGlobal.cpp'))
    args=shlex.split(entry['command']);opts=[];skip=False
    for a in args[1:]:
        if skip:skip=False;continue
        if a=='-o':skip=True;continue
        if a in ('-c',entry['file']):continue
        opts.append(a)
    # Runtime performance requested at -O2, regardless of validation Release.
    opts=[a for a in opts if not a.startswith('-O')]+['-O2']
    out=m.WORK/f'bs-bin/{label}';out.mkdir(parents=True,exist_ok=True)
    source=m.EVIDENCE/('microbench.cpp' if kind=='microbench' else 'reload_probe.cpp')
    obj=out/f'{kind}.o';exe=out/kind
    cmd=['g++-13',*opts,'-c',str(source),'-o',str(obj)]
    m.run(cmd,m.EVIDENCE/f'probe-{label}-{kind}-compile.log')
    target='HotReloadFallback' if kind=='reload' else 'eventsExample'
    link=shlex.split((build/f'CMakeFiles/{target}.dir/link.txt').read_text())
    # Preserve production dependencies and export/whole-archive flags;
    # replace just the application objects and output.
    command=[link[0]];skip=False
    for a in link[1:]:
        if skip:skip=False;continue
        if a=='-o':skip=True;continue
        if a.endswith('.o'):continue
        command.append(a)
    command[1:1]=[str(obj)]
    command+=['-o',str(exe)]
    m.run(command,m.EVIDENCE/f'probe-{label}-{kind}-link.log',cwd=build)
    rows.append(dict(stage='probe-build',kind=kind,compile_command=cmd,link_command=command))
    if kind=='microbench':
        _,text=m.run([exe,'abi'],m.EVIDENCE/f'probe-{label}-abi.log')
        rows.append(dict(stage='abi-probe',output=text,returncode=0))
        return exe
    guest=next(build.glob('libguest.so'))
    seconds,text=m.run([exe,guest],m.EVIDENCE/f'probe-{label}-reload-run.log')
    rows.append(dict(stage='reload-probe',returncode=0,seconds=seconds,output=text))
