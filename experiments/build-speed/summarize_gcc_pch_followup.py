"""Summarize follow-up evidence; audit cache outcomes per compiler invocation."""
import collections
from datetime import datetime
import gzip
import json
from pathlib import Path
import re
import statistics
import shutil

from common import HERE

OUT = HERE/'results'


def evidence_text(path):
    if path.exists():
        return path.read_text()
    with gzip.open(str(path)+'.gz', 'rt') as stream:
        return stream.read()


def invocations(path):
    calls = collections.defaultdict(lambda: {'results': []})
    if not path.exists():
        return []
    # Concurrent ccache processes can interleave writes, even within a line.
    for match in re.finditer(r'\[(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d+)\s+(\d+)\s*\]\s+([^\n]*?)(?=\[\d{4}-|\n|$)', path.read_text()):
        call = calls[match[2]]
        stamp = datetime.fromisoformat(match[1])
        call.setdefault('start', stamp.isoformat())
        call['end'] = stamp.isoformat()
        message = match[3]
        if message.startswith('Command line: '):
            call['command'] = message[14:]
        if message.startswith('Result: '):
            call['results'].append(message[8:])
    for call in calls.values():
        command = call.get('command', '')
        call['kind'] = ('producer' if '-c++-header' in command or
                        ('cmake_pch.hxx.cxx' in command and ' -c ' in command)
                        else 'pch_user' if 'cmake_pch.hxx' in command else 'ordinary')
        call['hit'] = any(x in call['results'] for x in ['direct_cache_hit', 'preprocessed_cache_hit'])
        call['log_span_seconds'] = (datetime.fromisoformat(call['end'])-
                                    datetime.fromisoformat(call['start'])).total_seconds()
    return list(calls.values())


def main():
    rows = [json.loads(s) for s in (OUT/'gcc-pch-followup1.jsonl').read_text().splitlines()]
    previous = [json.loads(s) for s in (OUT/'gcc-pch.jsonl').read_text().splitlines()]
    samples = [r for r in rows if r['type'] == 'sample']
    lines = ['| Config | Action | ccache OFF: PCH off / on median [range] s | ccache ON: PCH off / on median [range] s | ON cache: Δ PCH |',
             '|---|---|---|---|---:|']
    audit = []
    for config in ['RelWithDebInfo', 'Debug']:
        for action in ['cold', 'warm', 'cpp', 'header']:
            old_action = 'clean' if action in ['cold', 'warm'] else action
            old_cells, new_cells, medians = [], [], []
            for state in ['off', 'on']:
                old = [r['seconds'] for r in previous if r['type'] == 'sample' and
                       re.fullmatch(f'gcc-{config}-{state}-r[1-5]-{old_action}', r['label'])]
                current = [r for r in samples if re.fullmatch(f'fu1-g\\+\\+-{config}-{state}-r[1-5]-{action}', r['label'])]
                values = [r['seconds'] for r in current]
                def cell(v):
                    return f'{statistics.median(v):.3f} [{min(v):.3f}–{max(v):.3f}]' if v else 'pending'
                old_cells.append(cell(old))
                new_cells.append(cell(values))
                medians.append(statistics.median(values) if values else None)
                for r in current:
                    calls = invocations(OUT/(r['label']+'.ccache.log'))
                    audit.append(dict(label=r['label'], seconds=r['seconds'], stats=r['stats_delta'],
                                      calls=calls, before=r['before']))
            delta = f'{(medians[1]/medians[0]-1)*100:+.1f}%' if all(medians) else 'pending'
            lines.append(f'| {config} | {action} | {" / ".join(old_cells)} | {" / ".join(new_cells)} | {delta} |')
    (OUT/'gcc-pch-followup1-table.md').write_text('\n'.join(lines)+'\n')
    (OUT/'gcc-pch-followup1-cache-audit.json').write_text(json.dumps(audit, indent=2)+'\n')
    print('\n'.join(lines))
    for r in audit:
        counts = collections.Counter((c['kind'], c['hit']) for c in r['calls'])
        print(r['label'], dict(counts), {k:v for k,v in r['stats'].items() if v and
              k in ['direct_cache_hit', 'preprocessed_cache_hit', 'cache_miss', 'could_not_use_precompiled_header']})
    binaries = [r for r in rows if r['type'] == 'binary' and r['label'].endswith('-binary')]
    table = ['| Compiler / config | PCH | Executable bytes | size text / data / bss | Stripped bytes | App .o sum bytes |',
             '|---|---|---:|---|---:|---:|']
    differences = []
    for compiler in ['g++', 'clang++-18']:
        for config in ['RelWithDebInfo', 'Debug']:
            pair = {}
            for state in ['off', 'on']:
                label = f'fu1-{compiler}-{config}-{state}-binary'
                r = next((r for r in binaries if r['label'] == label), None)
                if not r:
                    continue
                pair[state] = r
                size = r['size'].splitlines()[1].split()[:3]
                table.append(f'| {compiler} / {config} | {state.upper()} | {r["executable_bytes"]:,} | {" / ".join(size)} | {r["stripped_bytes"]:,} | {r["object_bytes"]:,} |')
            if len(pair) < 2:
                continue
            def sections(r):
                return {m[1]: int(m[2], 16) for m in re.finditer(
                    r'\[\s*\d+\]\s+(\S+)\s+\S+\s+\S+\s+\S+\s+([0-9a-fA-F]+)',
                    (OUT/(r['label']+'.sections.txt')).read_text())}
            def symbols(r):
                return collections.Counter((m[3], m[4], int(m[2], 16)) for m in re.finditer(
                    r'^([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+(\w)\s+(.+)$',
                    evidence_text(OUT/(r['label']+'.nm.txt')), re.M))
            a, b = map(sections, [pair['off'], pair['on']])
            sa, sb = map(symbols, [pair['off'], pair['on']])
            differences.append(dict(compiler=compiler, config=config,
                section_delta_bytes={k: b.get(k, 0)-a.get(k, 0) for k in sorted(a.keys()|b.keys())
                                     if b.get(k, 0) != a.get(k, 0)},
                symbols_removed=list((sa-sb).elements()), symbols_added=list((sb-sa).elements()),
                stripped_identical=pair['off']['stripped_sha256'] == pair['on']['stripped_sha256']))
    (OUT/'gcc-pch-followup1-binaries.md').write_text('\n'.join(table)+'\n')
    (OUT/'gcc-pch-followup1-binary-diff.json').write_text(json.dumps(differences, indent=2)+'\n')
    # Full Debug link maps are large; compress evidence only after every build
    # and timed diagnostic has completed, so compression cannot add sample noise.
    if len(binaries) == 8 and rows[-1]['type'] == 'complete':
        paths = [OUT/(r['label']+'.link.map') for r in binaries]
        paths += list(OUT.glob('fu1-*.nm.txt'))
        for path in paths:
            if path.exists():
                with path.open('rb') as src, gzip.open(str(path)+'.gz', 'wb') as dst:
                    shutil.copyfileobj(src, dst)
                path.unlink()


if __name__ == '__main__':
    main()
