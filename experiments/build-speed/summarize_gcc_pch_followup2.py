"""Render FU2 timing/counter tables and audit all per-invocation evidence."""
import collections
from datetime import datetime
from pathlib import Path
import json
import re
import statistics

from common import HERE

OUT = HERE/'results'
PREFIX = 'gcc-pch-followup2'


def invocations(path):
    """Short PID-tagged source records survive interleaved long command writes."""
    calls = collections.defaultdict(lambda: {'results': []})
    for match in re.finditer(r'\[(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d+)\s+(\d+)\s*\]\s+([^\n]*?)(?=\[\d{4}-|\n|$)', path.read_text()):
        call = calls[match[2]]
        call['pid'] = match[2]
        call.setdefault('start', match[1])
        call['end'] = match[1]
        message = match[3]
        for prefix, key in [('Command line: ', 'command'), ('Source file: ', 'source')]:
            if message.startswith(prefix):
                call[key] = message[len(prefix):]
        if message.startswith('Result: '):
            call['results'].append(message[8:])
    for call in calls.values():
        assert call.get('source'), call
        command = call.get('command', '')
        call['kind'] = ('producer' if Path(call['source']).name == 'cmake_pch.hxx.cxx'
                        else 'pch_user' if 'cmake_pch.hxx' in command else 'ordinary')
        call['hit'] = any(x in call['results'] for x in ['direct_cache_hit', 'preprocessed_cache_hit'])
        call['command_source_truncated'] = call['source'] not in command
        call['log_span_seconds'] = (datetime.fromisoformat(call['end']) -
                                    datetime.fromisoformat(call['start'])).total_seconds()
    return list(calls.values())


def main():
    rows = [json.loads(line) for line in (OUT/(PREFIX+'.jsonl')).read_text().splitlines()]
    samples = [r for r in rows if r['type'] == 'sample']
    checks = {r['label']: r for r in rows if r['type'] == 'sample_check'}
    assert len(samples) == len(checks) == 90
    assert len({r['label'] for r in samples}) == 90
    assert all(r['returncode'] == 0 for r in rows if 'returncode' in r)
    assert all(r['core_unchanged'] for r in checks.values())
    configs = [r for r in rows if r['type'] == 'configuration']
    assert len(configs) == 6 and all(r['ordinary_tus'] == 32 and r['header_tus'] == 10 for r in configs)
    deps = [r for r in rows if r['type'] == 'header_dependencies']
    assert len(deps) == 30 and all(r['count'] == 10 for r in deps)
    baselines = [r for r in rows if r['type'] == 'baseline_check']
    assert len(baselines) == 30
    assert all(r['source_sha256'] == baselines[0]['source_sha256'] for r in baselines)
    for compiler in ['g++', 'clang++-18']:
        for state in ['off', 'on', 'on-skip']:
            hashes = {r['compile_commands_sha256'] for r in baselines
                      if re.fullmatch(re.escape(f'{PREFIX}-{compiler}-{state}')+r'-r[1-5]', r['label'])}
            assert len(hashes) == 1
    edits = [c['edit'] for c in checks.values() if c['edit']]
    assert len(edits) == len({e['value'] for e in edits}) == 60
    assert rows[-1]['type'] == 'complete'
    lines, counters, audit = [], [], []
    states = ['off', 'on', 'on-skip']
    actions = ['warm', 'cpp', 'header']
    names = {'warm': 'warm clean', 'cpp': 'cpp body edit (1 TU)', 'header': 'header edit (10 TUs)'}
    for compiler in ['g++', 'clang++-18']:
        expected_order = [f'{PREFIX}-{compiler}-{state}-r{n}-{action}'
                          for n in range(1, 6) for state in states for action in actions]
        actual_order = [r['label'] for r in samples if r['label'].startswith(f'{PREFIX}-{compiler}-')]
        assert actual_order == expected_order
        lines += [f'**{compiler}, RelWithDebInfo, warm private ccache**', '',
                  '| Action | PCH OFF | PCH ON | PCH ON + icon skip |', '|---|---:|---:|---:|']
        for action in actions:
            cells = []
            for state in states:
                group = [r for r in samples if re.fullmatch(
                    re.escape(f'{PREFIX}-{compiler}-{state}')+f'-r[1-5]-{action}', r['label'])]
                assert len(group) == 5
                times = [r['seconds'] for r in group]
                median = statistics.median(times)
                if state == 'off':
                    baseline = median
                delta = '' if state == 'off' else f'; Δ {median-baseline:+.3f} s ({(median/baseline-1)*100:+.1f}%)'
                cells.append(f'{median:.3f} [{min(times):.3f}–{max(times):.3f}]{delta}')
                observed = collections.Counter()
                for r in group:
                    calls = invocations(OUT/(r['label']+'.ccache.log'))
                    config = next(c for c in configs if c['label'] == f'{PREFIX}-{compiler}-{state}')
                    for call in calls:
                        entry = next(e for e in config['compile_commands']
                                     if Path(e['file']).name == Path(call['source']).name)
                        kind = ('producer' if Path(call['source']).name == 'cmake_pch.hxx.cxx'
                                else 'pch_user' if 'cmake_pch.hxx' in entry['command'] else 'ordinary')
                        if call['command_source_truncated']:
                            call['kind'] = kind
                            call['classification_evidence'] = 'compile database and PID-tagged source record'
                        else:
                            assert call['kind'] == kind
                    d = r['stats_delta']
                    values = (d['direct_cache_hit'], d['preprocessed_cache_hit'], d['cache_miss'], d['unsupported_code_directive'])
                    observed[values] += 1
                    # Every compiler invocation must have exactly one classified outcome.
                    outcomes = collections.Counter(x for c in calls for x in c['results']
                        if x in ['direct_cache_hit', 'preprocessed_cache_hit', 'cache_miss', 'unsupported_code_directive'])
                    assert tuple(outcomes[k] for k in ['direct_cache_hit', 'preprocessed_cache_hit', 'cache_miss', 'unsupported_code_directive']) == values
                    sources = [c['source'] for c in calls]
                    if action == 'warm':
                        icons = [c for c in calls if c['source'].endswith('_icon.cpp')]
                        assert len(icons) == 1 and 'unsupported_code_directive' in icons[0]['results']
                        assert not icons[0]['hit']
                        assert ('cmake_pch.hxx' in icons[0]['command']) == (state == 'on')
                        producers = [c for c in calls if c['kind'] == 'producer']
                        assert len(producers) == (state != 'off') and all(c['hit'] for c in producers)
                        users = [c for c in calls if c not in icons and c not in producers]
                        assert len(users) == 32 and all(c['hit'] for c in users)
                    if action == 'cpp':
                        assert len(calls) == 1 and 'Widget20.cpp' in sources[0]
                    elif action == 'header':
                        assert len(calls) == 10
                        assert all(any(re.search(rf'/Widget{i}\.cpp(?:\s|$)', s) for s in sources) for i in range(10))
                    audit.append(dict(label=r['label'], calls=calls, counter_values=values,
                                      check=checks[r['label']], before=r['before'], seconds=r['seconds']))
                counters.append(f'| {compiler} | {names[action]} | {state} | '+
                                '; '.join(' / '.join(map(str, values))+f' ({count}/5)' for values, count in observed.items())+' |')
            lines.append(f'| {names[action]} | '+ ' | '.join(cells)+' |')
        lines.append('')
    lines += ['Counters per sample: direct hits / preprocessed hits / misses / uncacheable; frequency in parentheses.', '',
              '| Compiler | Action | Variant | D / P / M / U |', '|---|---|---|---|', *counters]
    (OUT/(PREFIX+'-tables.md')).write_text('\n'.join(lines)+'\n')
    (OUT/(PREFIX+'-cache-audit.json')).write_text(json.dumps(audit, indent=2)+'\n')
    flags = [r['label'] for r in checks.values() if r['flagged']]
    validation = dict(samples=len(samples), core_checks=len(checks), configurations=len(configs),
        header_dependency_checks=len(deps), identical_source_baselines=len(baselines), unique_edits=len(edits), flagged_samples=flags,
        quiet_timeouts=[r['label'] for r in samples if r['before']['quiet_timeout']],
        start_load_min=min(r['before']['loadavg'][0] for r in samples),
        start_load_max=max(r['before']['loadavg'][0] for r in samples),
        visible_process_max=max(r['before']['foreign_compiler_count'] for r in samples),
        three_log_lines=all(len(r['before']['tcbuild_tail']) == 3 for r in samples),
        max_verification_bytes=max(r[p]['verification_bytes'] for r in rows for p in ['before', 'after'] if p in r),
        min_free_root_bytes=min(r[p]['free_root_bytes'] for r in rows for p in ['before', 'after'] if p in r),
        cleanup=rows[-1], invocation_counters_match=True,
        compiler_invocations=sum(len(r['calls']) for r in audit),
        interleaved_command_records=sum(c['command_source_truncated'] for r in audit for c in r['calls']))
    (OUT/(PREFIX+'-validation.json')).write_text(json.dumps(validation, indent=2)+'\n')
    print('\n'.join(lines))
    print(json.dumps(validation, indent=2))


if __name__ == '__main__':
    main()
