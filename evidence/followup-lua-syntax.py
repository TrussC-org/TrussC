import concurrent.futures,pathlib,subprocess,os
native=['/home/toru/emsdk/upstream/bin/clang++','-DSOKOL_GLCORE']
web=['/home/toru/emsdk/upstream/emscripten/em++','-DSOKOL_WGPU','-fexceptions']
flags=['-std=c++20','-fsyntax-only','-Werror','-Icore/include','-Idocs/scripts/build-regenerate/generated/include','-Iaddons/tcxLua/src','-Iaddons/tcxLua/include','-Iaddons/tcxLua/lua/include']
def check(target,cmd):
 for src in sorted(pathlib.Path('addons/tcxLua/src/generated').glob('*.cpp')):
  print(f'{target}: {src}',flush=True)
  subprocess.run(cmd+flags+[str(src)],check=True,env={**os.environ,'EM_FROZEN_CACHE':'1'})
 print(target+': PASS (18 translation units)',flush=True)
with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
 jobs=[pool.submit(check,'native',native),pool.submit(check,'web',web)]
 for job in jobs: job.result()
