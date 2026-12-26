"""The child must keep the code passed to ::exit, including atexit checks."""
import subprocess
import sys

result = subprocess.run([sys.argv[1], "--gpu-check"], timeout=60, check=False)
print(f"directExitGpu: exit status {result.returncode} (expected 7)", flush=True)
sys.exit(0 if result.returncode == 7 else 1)
