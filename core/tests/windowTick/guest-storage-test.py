#!/usr/bin/env python3
"""Real Linux guest storage lifetime under normal and persistent OOM retirement."""
from pathlib import Path
import shlex,subprocess,os
root=Path(__file__).resolve().parents[3]; scratch=Path(os.environ.get("TC_GUEST_STORAGE_OUTPUT", root/".build/c1f1/guest-probe"));scratch.mkdir(parents=True,exist_ok=True)
build=root/'core/tests/allCoreTests/build-linux'
import sys
sys.path.insert(0, str(root / '.github/scripts'))
from compile_commands import load_compile_commands, load_link_libraries, probe_build
build = probe_build(build)
entries=load_compile_commands(build)
entry=next(x for x in entries if x['file'].endswith('tcWindowRuntime.cpp'))
args=shlex.split(entry['command']); compiler=args.pop(0); flags=[];skip=False
for x in args:
 if skip:skip=False;continue
 if x=='-o':skip=True;continue
 if x=='-c' or x.endswith('tcWindowRuntime.cpp') or x.startswith(('-O','-g')):continue
 flags.append(x)
libs = load_link_libraries(build)
subprocess.run([compiler,*flags,'-O0','-g0','-fPIC','-fno-gnu-unique','-Wl,-Bsymbolic','-shared',str(root/'core/tests/windowTick/guest-storage-guest.cpp'),'-o',str(scratch/'guest.so')],check=True)
subprocess.run([compiler,*flags,'-O0','-g0','-rdynamic',str(root/'core/tests/windowTick/guest-storage.cpp'),*libs,'-o',str(scratch/'host')],cwd=build,check=True)
subprocess.run([str(scratch/'host'),str(scratch/'guest.so')],check=True)
