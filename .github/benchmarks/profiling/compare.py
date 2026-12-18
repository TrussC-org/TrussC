#!/usr/bin/env python3
"""Run two prebuilt benchmarks in five alternating paired rounds; no builds."""
import argparse
import json
import math
import statistics
import subprocess
from pathlib import Path


def positive_finite(value):
    number = float(value)
    if not math.isfinite(number) or number <= 0:
        raise argparse.ArgumentTypeError('must be finite and positive')
    return number


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--frames', type=int, default=6000)
    parser.add_argument('--sample', action='store_true')
    parser.add_argument('--hz', type=positive_finite, default=1000)
    parser.add_argument('--window', type=positive_finite, default=60)
    parser.add_argument('--metric', choices=('ns_per_frame', 'process_cpu_seconds'), default='ns_per_frame')
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    rows = []
    for turn in range(5):
        for label in (('baseline', 'candidate') if turn % 2 == 0 else ('candidate', 'baseline')):
            command = [str(getattr(args, label).resolve()), '--frames', str(args.frames)]
            if args.sample and label == 'candidate':
                command.extend(('--sample', '--quiet', '--hz', str(args.hz), '--window', str(args.window)))
            result = subprocess.run(command, text=True, encoding='utf-8', stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, check=True)
            (args.out / f'{turn + 1}-{label}.log').write_text(result.stdout, encoding='utf-8')
            data = next(json.loads(line) for line in reversed(result.stdout.splitlines())
                        if line.startswith('{"frames":'))
            rows.append(dict(round=turn + 1, variant=label, **data))
    ratios = []
    for turn in range(1, 6):
        pair = {r['variant']: r[args.metric] for r in rows if r['round'] == turn}
        ratios.append(100 * (pair['candidate'] / pair['baseline'] - 1))
    report = dict(metric=args.metric, rows=rows, paired_percent=ratios, median_percent=statistics.median(ratios))
    (args.out / 'results.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
