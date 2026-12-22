#!/usr/bin/env python3
"""Check every generated PBR/shadow backend, including SPIR-V instructions."""
import argparse
import re
import struct
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('headers', type=Path, help='generated/include/tc/gpu/shaders')
args = parser.parse_args()
backends = {'glsl430', 'glsl300es', 'hlsl5', 'metal_macos', 'metal_ios', 'metal_sim', 'wgsl', 'spirv_vk'}
for filename, prefix in [('meshPbr.glsl.h', 'tc_pbr_fs_pbr'), ('shadowDepth.glsl.h', 'tc_shadow_fs_shadow')]:
    text = (args.headers / filename).read_text(encoding='utf-8')
    checked = set()
    pattern = r'static const uint8_t (' + prefix + r'(?:_cutout)?_(?:source|bytecode)_(\w+))\[\d+\] = \{(.*?)\};'
    for name, backend, values in re.findall(pattern, text, re.S):
        data = bytes(int(value, 16) for value in re.findall(r'0x([0-9a-fA-F]{2})', values))
        cutout = '_cutout_' in name
        if backend == 'spirv_vk':
            words = struct.unpack('<' + 'I' * (len(data)//4), data)
            offset = 5
            discard = False
            while offset < len(words):
                count, opcode = words[offset] >> 16, words[offset] & 0xffff
                assert count, name
                if filename == 'shadowDepth.glsl.h' and not cutout:
                    assert opcode not in {25, 26, 27}, name  # Image, Sampler, SampledImage types
                discard |= opcode in {252, 4416, 5380}  # Kill, TerminateInvocation, DemoteToHelperInvocation
                offset += count
        else:
            source = data.decode('utf-8')
            discard = bool(re.search(r'\b(?:discard|discard_fragment|clip)\b', source))
            if filename == 'shadowDepth.glsl.h' and not cutout:
                assert not re.search(r'\b(?:texture\w*|sampler\w*)\b', source), name
        assert discard == cutout, name
        checked.add((backend, cutout))
        print('PASS:', name, 'cutout=' + str(cutout))
    assert checked == {(backend, cutout) for backend in backends for cutout in (False, True)}, checked
