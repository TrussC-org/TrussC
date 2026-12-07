"""Read compiler and link metadata from an app and its independent core entry."""
import json
import os
from pathlib import Path
import re
import shlex


def probe_build(default):
    """Allow the harness runner to supply its fresh, isolated app metadata."""
    return Path(os.environ.get('TC_CORE_TEST_BUILD', default))


def core_entry(build):
    """Resolve the authoritative pointer; never fall back to an old core tree."""
    marker = Path(build) / 'tc_core/entry.txt'
    value = marker.read_text(encoding='utf-8').strip()
    if not value:
        raise ValueError(f'Empty core entry pointer: {marker}')
    return Path(value)


def core_generated_include(build):
    return core_entry(build) / 'generated/include'


def core_archive(build):
    entry = core_entry(build)
    cache = (entry / 'CMakeCache.txt').read_text(encoding='utf-8')
    config = re.search(r'^CMAKE_BUILD_TYPE:STRING=(.*)$', cache, re.MULTILINE)
    if config is None:
        raise ValueError(f'Single-config core metadata required: {entry}')
    artifacts = entry / f'CoreArtifacts-{config[1]}.cmake'
    match = re.search(r'set\(archive \[(=*)\[(.*?)\]\1\]\)',
                      artifacts.read_text(encoding='utf-8'))
    if match is None:
        raise ValueError(f'Missing archive in {artifacts}')
    return Path(match[2])


def load_compile_commands(build):
    build = Path(build)
    entries = json.loads((build / 'compile_commands.json').read_text(encoding='utf-8'))
    if (build / 'tc_core/entry.txt').is_file():
        core = core_entry(build)
        core_entries = json.loads((core / 'compile_commands.json').read_text(encoding='utf-8'))
        # Old app databases may still contain core TUs and obsolete include paths.
        files = {e['file'] for e in core_entries}
        entries = [e for e in entries if e['file'] not in files] + core_entries
    return entries


def load_link_libraries(build):
    """Keep app link dependencies, replacing its core archive via the pointer."""
    build = Path(build)
    target = os.environ.get('TC_CORE_TEST_LINK_TARGET', 'allCoreTests')
    link = shlex.split((build / f'CMakeFiles/{target}.dir/link.txt').read_text(encoding='utf-8'))
    start = next(i for i, arg in enumerate(link) if arg.endswith('libTrussC.a'))
    archive = str(core_archive(build))
    libraries = [archive if arg.endswith('libTrussC.a') else arg for arg in link[start:]]
    return [str(build / arg) if not arg.startswith('-') and not Path(arg).is_absolute()
            else arg for arg in libraries]
