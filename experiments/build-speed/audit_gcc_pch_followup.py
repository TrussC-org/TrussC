"""Read-only evidence audit for the completed follow-up."""
import collections
import gzip
import json
import re

from common import HERE, ROOT
from summarize_gcc_pch_followup import invocations


def main():
    out = HERE/'results'
    rows = [json.loads(s) for s in (out/'gcc-pch-followup1.jsonl').read_text().splitlines()]
    samples = [r for r in rows if r['type'] == 'sample' and not r['ccache_disabled']]
    assert len(samples) == 80, len(samples)
    expected_order = [f'fu1-g++-{config}-{state}-r{repeat}-{action}'
                      for config in ['RelWithDebInfo', 'Debug']
                      for repeat in range(1, 6) for state in ['off', 'on']
                      for action in ['cold', 'warm', 'cpp', 'header']]
    assert [r['label'] for r in samples] == expected_order
    core = {r['label'] for r in rows if r['type'] == 'core_check' and r['unchanged']}
    for r in samples:
        assert r['returncode'] == 0 and r['label'] in core
        assert len(r['before']['tcbuild_tail']) == 3
        assert r['before']['quiet_timeout'] or (r['before']['loadavg'][0] < 2 and
                                                r['before']['foreign_compiler_count'] == 0)
        assert r['sloppiness'] == 'pch_defines,time_macros'
        state = re.search(r'-(off|on)-r', r['label'])[1]
        action = r['label'].rsplit('-', 1)[1]
        expected_hits = 0 if action == 'cold' else (32+(state == 'on') if action == 'warm'
                                                   else 1 if action == 'cpp' else 5)
        expected_miss = 32+(state == 'on') if action == 'cold' else 0
        stats = r['stats_delta']
        hits = stats.get('direct_cache_hit', 0)+stats.get('preprocessed_cache_hit', 0)
        assert hits == expected_hits and stats['cache_miss'] == expected_miss, r['label']
        calls = invocations(out/(r['label']+'.ccache.log'))
        assert sum(c['hit'] for c in calls) == hits, r['label']
        if state == 'on':
            producers = [c for c in calls if c['kind'] == 'producer']
            if action in ['cold', 'warm']:
                assert len(producers) == 1 and producers[0]['hit'] == (action == 'warm')
            else:
                assert not producers
    binaries = [r for r in rows if r['type'] == 'binary' and r['label'].endswith('-binary')]
    assert len(binaries) == 8, len(binaries)
    assert sum(r['type'] == 'binary_core_check' and r['unchanged'] for r in rows) == 4
    for r in binaries:
        assert r['object_count'] == 33
        assert len(r['probe_object_copies']) > 1 and len(r['probe_linked']) == 1, r['label']
        assert r['total_comdat'] > r['unique_comdat']
        path = out/(r['label']+'.link.map')
        text = path.read_text() if path.exists() else gzip.open(str(path)+'.gz', 'rt').read()
        assert 'Discarded input sections' in text
    diagnostics = [r for r in rows if r['type'] == 'sample' and r['ccache_disabled']]
    assert len(diagnostics) == 4 and all(r['returncode'] == 0 for r in diagnostics)
    assert all(r['returncode'] == 0 for r in rows if r['type'] == 'command')
    assert not (ROOT/'.verification/bs/followup1').exists()
    disks = [r[k] for r in rows for k in ['before', 'after', 'initial_disk', 'disk_before', 'disk_after']
             if k in r and 'verification_bytes' in r[k]]
    result = dict(cache_samples=len(samples), core_checks=len(core), binary_pairs=len(binaries)//2,
                  icon_diagnostics=len(diagnostics), quiet_timeouts=sum(r['before']['quiet_timeout']
                  for r in samples+diagnostics), max_verification_bytes=max(d['verification_bytes'] for d in disks),
                  minimum_free_root_bytes=min(d['free_root_bytes'] for d in disks),
                  start_load_range=[min(r['before']['loadavg'][0] for r in samples+diagnostics),
                                    max(r['before']['loadavg'][0] for r in samples+diagnostics)],
                  tcbuild_tail_lines=3, cache_invocation_logs_match_counters=True,
                  process_visibility='sandbox only; foreign host count unavailable', cleanup=True)
    (out/'gcc-pch-followup1-audit.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
