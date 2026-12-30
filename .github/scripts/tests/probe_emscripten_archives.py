#!/usr/bin/env python3
"""Opt-in real archive probe. Transport seam exists only in this test script.

python3 probe_emscripten_archives.py --archives /path/to/archives --cache /scratch/cache
Runs the embedded installer in Windows mode; never executes SDK binaries.
"""
import argparse
import json
from pathlib import Path
import subprocess

from test_emscripten_sdk import WORKER, PIN, CMAKE
from test_trusscli_emscripten_layout import archive_name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archives', type=Path, required=True)
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--evidence', type=Path, required=True)
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    manifest = json.loads(json.dumps(PIN))
    for artifact in manifest['platforms']['windows-x86_64'].values():
        local = args.archives / archive_name(artifact['url'])
        assert local.is_file(), local
        artifact['url'] = local.resolve().as_uri()
    # The production worker still accepts only its pinned HTTPS origin. This
    # copied test script alone admits file://, with the production hashes intact.
    worker = WORKER.replace('^https://storage[.]googleapis[.]com/webassembly/emscripten-releases-builds/[^?#]+$', '^file:///.+$')
    for mode in ('forced-failure', 'retry', 'reuse'):
        script = worker
        if mode == 'forced-failure':
            script = script.replace('foreach(path IN LISTS required)\n    if(NOT EXISTS "${staging}', 'list(APPEND required "forced-missing-file")\nforeach(path IN LISTS required)\n    if(NOT EXISTS "${staging}')
        path = args.evidence / (mode + '.cmake')
        path.write_text(script, encoding='utf-8')
        with (args.evidence / (mode + '.log')).open('w', encoding='utf-8') as output:
            result = subprocess.run([CMAKE, '-Dcommand=install', '-Dcache=' + str(args.cache.resolve()),
                                     '-Dversion=' + PIN['version'], '-Dhost=windows-x86_64',
                                     '-Dmanifest=' + json.dumps(manifest), '-P', str(path.resolve())], stdout=output, stderr=subprocess.STDOUT)
        assert (result.returncode != 0) == (mode == 'forced-failure'), mode
        if mode == 'forced-failure':
            files = {str(p.relative_to(args.cache)): p.stat().st_size for p in sorted(args.cache.rglob('*')) if p.is_file()}
            (args.evidence / 'cache-after-failure.json').write_text(json.dumps(files, indent=2) + '\n', encoding='utf-8')
            assert not list((args.cache / 'emsdk').iterdir())
            assert len(list((args.cache / '.emsdk-archives').iterdir())) == 3
        else:
            sdk = args.cache / 'emsdk' / PIN['version']
            config = {'__file__': str(sdk / '.emscripten')}
            exec((sdk / '.emscripten').read_text(encoding='utf-8'), config)
            assert config['NODE_JS'] == str(sdk / 'node/bin/node.exe')
            assert Path(config['NODE_JS']).is_file()
            assert (sdk / 'python/python.exe').is_file()
            assert (sdk / '.installed.json').is_file()
        print(mode + ': passed', flush=True)


if __name__ == '__main__':
    main()
