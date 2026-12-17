#!/usr/bin/env python3
"""Deterministic cost-balanced native core-test assignment (#1944).

Largest measured/estimated build first, then lowest loaded shard (ties by name/index).
Shard 1 reserves AllFeatures/tooling time; other shards reserve cold core startup.
No test is dropped. OS-specific measurements fall back to category defaults.
"""
import json
from pathlib import Path

COSTS = Path(__file__).with_name('core_test_costs.json')


def assign_shards(groups, count, preset, costs=None):
    costs = costs if costs is not None else json.loads(COSTS.read_text(encoding='utf-8'))
    loads = [costs['shard_1_reserve'].get(preset, 0)] + [
        costs.get('cold_shard_reserve', {}).get(preset, 0)] * (count - 1)
    assignments = [{} for _ in range(count)]
    scale = costs.get('platform_scale', {}).get(preset, 1)
    def test_cost(kind, path):
        value = costs['tests'].get(Path(path).name, costs['defaults'][kind])
        if isinstance(value, dict):
            return value.get(preset, costs['defaults'][kind] * scale)
        return value * scale

    items = [(kind, str(path), test_cost(kind, path))
             for kind, paths in groups.items() for path in paths]
    for kind, path, cost in sorted(items, key=lambda item: (-item[2], Path(item[1]).name, item[0])):
        index = min(range(count), key=lambda i: (loads[i], i))
        assignments[index].setdefault(kind, []).append(path)
        loads[index] += cost
    return assignments, loads


def main():
    import argparse
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'examples'))
    import build_all as runner
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--preset', choices=('linux', 'windows'), required=True)
    parser.add_argument('--shards', type=int, default=5)
    args = parser.parse_args()
    if args.shards < 1:
        parser.error('--shards must be positive')
    tests = runner.find_core_tests(runner.ROOT_DIR)
    groups = {'combined': [t for t in runner.find_core_tests(runner.ROOT_DIR, True)
                           if runner.is_combined_core_test(t)],
              'own': [t for t in tests if not runner.is_combined_core_test(t)],
              'unit': runner.find_core_unit_tests(runner.ROOT_DIR)}
    assignments, loads = assign_shards(groups, args.shards, args.preset)
    for index, (assignment, load) in enumerate(zip(assignments, loads), 1):
        print(f'{args.preset} shard {index}/{args.shards}: estimated work + reserve {load:.1f}s')
        for kind in groups:
            print(f'  {kind}: ' + ', '.join(sorted(Path(t).name for t in assignment.get(kind, []))))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
