#!/usr/bin/env python3
"""Run every trusscli unittest module in a separate, bounded worker process."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
import subprocess
import sys
import tempfile
import time


TESTS = Path(__file__).resolve().parent / 'tests'


def run_module(module, log_dir):
    started = time.monotonic()
    log = log_dir / (module.stem + '.log')
    with log.open('w', encoding='utf-8') as output:
        try:
            result = subprocess.run(
                [sys.executable, '-m', 'unittest', 'discover',
                 '-s', str(module.parent), '-p', module.name, '-v'],
                stdout=output, stderr=subprocess.STDOUT)
            status = result.returncode
        except OSError as error:
            output.write(f'Could not start unittest: {error}\n')
            status = 1
    return module.name, status, time.monotonic() - started, log


def run_tests(test_dir, log_dir, jobs):
    modules = sorted(test_dir.glob('test_trusscli_*.py'))
    if not modules:
        print(f'No trusscli test modules found in {test_dir}', file=sys.stderr)
        return 1
    log_dir.mkdir(parents=True, exist_ok=True)
    results = []
    print(f'Running {len(modules)} modules with {jobs} workers', flush=True)
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        pending = [pool.submit(run_module, module, log_dir) for module in modules]
        for future in as_completed(pending):
            result = future.result()
            name, status, elapsed, log = result
            results.append(result)
            # Keep each complete log together so parallel unittest output stays readable.
            print(f'\n=== {name} (exit {status}, {elapsed:.3f}s) ===', flush=True)
            print(log.read_text(encoding='utf-8', errors='replace'), end='', flush=True)
    print('\nModule wall times (slowest first):', flush=True)
    for name, status, elapsed, _ in sorted(results, key=lambda result: (-result[2], result[0])):
        print(f'{elapsed:8.3f}s  {name} (exit {status})', flush=True)
    return int(any(status != 0 for _, status, _, _ in results))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--test-dir', type=Path, default=TESTS)
    parser.add_argument('--log-dir', type=Path)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    if args.log_dir:
        return run_tests(args.test_dir.resolve(), args.log_dir.resolve(), args.jobs)
    with tempfile.TemporaryDirectory(prefix='trusscli-tests-') as scratch:
        return run_tests(args.test_dir.resolve(), Path(scratch), args.jobs)


if __name__ == '__main__':
    sys.exit(main())
