#!/usr/bin/env python3
"""Compare the raw RGBA8 stream produced with TC_PBR_RECORD."""
import argparse
import json
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('before', type=Path)
parser.add_argument('after', type=Path)
args = parser.parse_args()
before, after = args.before.read_bytes(), args.after.read_bytes()
case_bytes = 64 * 64 * 4
expected_cases = 1376
if len(before) != expected_cases * case_bytes or len(before) != len(after):
    raise SystemExit('FAIL: incomplete or differently sized recordings')
maximum = 0
changed = 0
changed_cases = []
for case in range(expected_cases):
    start = case * case_bytes
    differences = [abs(a-b) for a, b in zip(before[start:start+case_bytes], after[start:start+case_bytes])]
    case_maximum = max(differences)
    maximum = max(maximum, case_maximum)
    changed += sum(value != 0 for value in differences)
    if case_maximum:
        changed_cases.append({'case': case, 'max_channel_difference': case_maximum})
print(json.dumps({'cases': expected_cases, 'bytes': len(before), 'max_channel_difference': maximum,
                  'changed_channels': changed, 'changed_cases': changed_cases}, indent=2))
raise SystemExit(1 if maximum > 1 else 0)
