#!/usr/bin/env python3
"""Linux nm/objdump gate for a built small app/test plus its TrussC archive.

Example (configure/build through your normal build guard first):
  python3 .github/scripts/check_profiler_binary.py --enabled 0 \
    --binary core/tests/profiling/bin/profiling --core core/build-linux/libTrussC.a
Run again with --enabled 1 after a RelWithDebInfo build. No builds or downloads.
"""
import argparse
from pathlib import Path
import re
import subprocess


def output(*command):
    return subprocess.check_output(command, text=True, encoding='utf-8')


def check(binary, core, enabled, guest_object=None):
    symbols = output('nm', '-C', str(core))
    # Shared on every OS (the symbolizer names differ between ELF and Mach-O).
    markers = ('sampleMainThread', 'snapshotProfile', 'ProfileStacks::intern',
               'profileScopeSlot', 'currentProfileScope()')
    for marker in markers:
        assert (marker in symbols) == enabled, (marker, enabled)
    if not enabled:
        assert not re.search(r'parseProfile|ProfilerState|aggregateProfile|snapshotProfile', symbols)
    disassembly = output('objdump', '-d', '-C', '--no-show-raw-insn', str(binary))
    blocks = re.split(r'(?m)^([0-9a-f]+ <[^\n]+>):\n', disassembly)
    for hook in ('setupTree', 'updateTree', 'drawTree', 'cleanupTree'):
        bodies = [blocks[i + 1] for i in range(1, len(blocks), 2)
                  if f'trussc::Node::{hook}()' in blocks[i]]
        assert bodies, f'{hook}: no emitted Node hook to inspect'
        for body in bodies:
            assert 'currentProfileScope()' not in body, hook + ': out-of-line slot call'
            if not enabled:
                assert not re.search(r'ProfileScope|profileScopeSlot|retireProfileNode', body), hook
    if guest_object:
        guest_symbols = output('nm', '-C', str(guest_object))
        assert ' U trussc::internal::currentProfileScope()' in guest_symbols
        assert 'profileScopeSlot' not in guest_symbols
    print(f'PASS: TC_PROFILER={int(enabled)} sampler/symbolizer/store symbols and all four Node hooks')


def check_scope_free_object(scoped, scope_free):
    def hooks(path):
        # Keep instruction bytes and relocations: an absent symbol reference
        # alone would not prove that scope setup left no instructions behind.
        blocks = re.split(r'(?m)^([0-9a-f]+ <[^\n]+>):\n', output('objdump', '-dr', '-C', str(path)))
        return {blocks[i].split(' <', 1)[1]: blocks[i + 1]
                for i in range(1, len(blocks), 2)
                if any(f'trussc::Node::{hook}()' in blocks[i]
                       for hook in ('setupTree', 'updateTree', 'drawTree', 'cleanupTree'))}
    actual, reference = hooks(scoped), hooks(scope_free)
    for hook in ('setupTree', 'updateTree', 'drawTree', 'cleanupTree'):
        assert any(f'trussc::Node::{hook}()' in name for name in actual), hook
    assert actual == reference, 'Node hook instructions/relocations differ from scope-free reference'
    print('PASS: all four Release Node hooks match scope-free instructions and relocations exactly')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, required=True)
    parser.add_argument('--core', type=Path, required=True)
    parser.add_argument('--enabled', type=int, choices=(0, 1), required=True)
    parser.add_argument('--guest-object', type=Path)
    parser.add_argument('--scope-object', type=Path)
    parser.add_argument('--scope-free-object', type=Path)
    args = parser.parse_args()
    check(args.binary, args.core, bool(args.enabled), args.guest_object)
    if args.scope_object or args.scope_free_object:
        assert args.enabled == 0 and args.scope_object and args.scope_free_object
        check_scope_free_object(args.scope_object, args.scope_free_object)
