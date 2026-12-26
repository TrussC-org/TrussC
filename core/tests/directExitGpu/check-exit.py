"""The child must keep the code passed to ::exit, including atexit checks."""
import os
import subprocess
import sys

env = dict(os.environ, MESA_SHADER_CACHE_DISABLE="true")
result = subprocess.run([sys.argv[1], "--gpu-check"], env=env, timeout=60, check=False)
print(f"directExitGpu: exit status {result.returncode} (expected 7)", flush=True)
sys.exit(0 if result.returncode == 7 else 1)
