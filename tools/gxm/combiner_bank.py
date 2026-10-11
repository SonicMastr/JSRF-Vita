"""Verify and embed private exact-key native combiner GXPs; never commit output."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
from vertex_bank import ARGUMENTS, digest, sha, tool_emitter

EMITTER_FILES = ['tools/gxm/combiner_bank_tool.cpp', 'libs/rhi/src/gxm/combiner_bank.cpp',
                 'libs/rhi/src/gxm/combiner_bank.h', 'libs/rhi/include/rhi/gxm_combiner_bank.h',
                 'libs/rhi/src/gles2/combiner_source.cpp', 'libs/rhi/src/gles2/combiner_source.h',
                 'libs/rhi/include/rhi/draw_types.h', 'libs/rhi/src/gxm/shaders/sampling.cginc',
                 'libs/rhi/src/gxm/sampling_source.h.in']


def emitter_digest(repo):
    result = hashlib.sha256()
    for name in EMITTER_FILES:
        result.update(name.encode()+b'\0'+(repo/name).read_bytes()+b'\0')
    return result.hexdigest()


def key_words(data):
    if len(data) != 42*4:
        raise ValueError('invalid complete combiner key length')
    words = struct.unpack('<42I', data)
    if words[34] > 8 or words[41] > 7 or any(mode not in (0, 1, 2, 4, 6) for mode in words[36:40]):
        raise ValueError('unsupported combiner key')
    return words


def read_identity(directory, repo, filename):
    identity = json.loads((directory/filename).read_text(encoding='utf-8'))
    if (not isinstance(identity, dict) or type(identity.get('schema')) is not int or
            identity['schema'] != 1 or identity.get('kind') != 'nv2a-gxm-combiners' or
            not digest(identity.get('generator_sha256')) or
            identity.get('emitter_sha256') != emitter_digest(repo)):
        raise ValueError('invalid or stale native combiner emitter identity')
    return identity


def records(directory, identity, emit, compiled=False):
    shaders = identity.get('shaders')
    if not isinstance(shaders, list) or not shaders or len(shaders) > 256:
        raise ValueError('invalid native combiner bank count')
    names, keys, verified = set(), set(), []
    for item in shaders:
        if not isinstance(item, dict):
            raise ValueError('invalid native combiner record')
        name = item.get('name')
        if not isinstance(name, str) or not re.fullmatch('combiner_[0-9]+', name) or name in names:
            raise ValueError('invalid or duplicate native combiner name')
        names.add(name)
        fields = [('key', 'key_sha256'), ('frag.cg', 'source_sha256')]
        if compiled:
            fields += [('frag.gxp', 'gxp_sha256'), ('frag.sdb', 'sdb_sha256')]
        data = {}
        for suffix, field in fields:
            content = (directory/(name+'.'+suffix)).read_bytes()
            if not content or not digest(item.get(field)) or sha(content) != item[field].lower():
                raise ValueError(name+': '+suffix+' digest differs')
            data[suffix] = content
        key_words(data['key'])
        if data['key'] in keys:
            raise ValueError('duplicate native combiner key')
        keys.add(data['key'])
        if emit(data['key']) != data['frag.cg']:
            raise ValueError(name+': source differs from current emitter')
        verified.append((item, data))
    return verified


def verify_bank(directory, repo, emit):
    identity = read_identity(directory, repo, 'identity.json')
    if (identity.get('arguments') != ARGUMENTS or identity.get('profile') != 'sce_fp_psp2' or
            not digest(identity.get('compiler_sha256')) or
            not isinstance(identity.get('compiler_version'), str) or not identity['compiler_version'].strip()):
        raise ValueError('native combiner compiler profile differs')
    return records(directory, identity, emit, True)


def generate_sources(directory, repo, tool, keys):
    # Input and output may share a directory. Snapshot before canonical output
    # names overwrite any unread input material.
    inputs = [file.read_bytes() for file in sorted(keys.glob('*.key'))]
    for data in inputs:
        key_words(data)
    directory.mkdir(parents=True, exist_ok=True)
    for filename in ('identity.json', 'source_identity.json'):
        (directory/filename).unlink(missing_ok=True)
    emit, seen, shaders = tool_emitter(tool), set(), []
    for data in inputs:
        if data in seen:
            continue
        seen.add(data)
        name = f'combiner_{len(shaders):04}'
        source = emit(data)
        (directory/(name+'.key')).write_bytes(data)
        (directory/(name+'.frag.cg')).write_bytes(source)
        shaders.append({'name': name, 'key_sha256': sha(data), 'source_sha256': sha(source)})
    identity = {'schema': 1, 'kind': 'nv2a-gxm-combiners', 'generator_sha256': sha(tool.read_bytes()),
                'emitter_sha256': emitter_digest(repo), 'shaders': shaders}
    records(directory, identity, emit)
    (directory/'source_identity.json').write_text(json.dumps(identity, indent=2)+'\n', encoding='utf-8')


def embed_bank(verified, output):
    lines = ['// Generated privately; never commit or distribute.',
             '#include <rhi/gxm_combiner_bank.h>', 'namespace rhi { namespace {']
    for i, (_, data) in enumerate(verified):
        lines.append(f'alignas(16) const uint8_t gxp_{i}[] = {{'+','.join(str(x) for x in data['frag.gxp'])+'};')
    lines.append('const GxmCombinerBankEntry entries[] = {')
    for i, (_, data) in enumerate(verified):
        lines.append('{{'+','.join(f'0x{x:08x}u' for x in key_words(data['key']))+f'}},gxp_{i},sizeof gxp_{i}'+'},')
    lines += ['};', '} // namespace',
              'GxmCombinerBank compiled_gxm_combiner_bank() { return {entries,sizeof entries/sizeof entries[0]}; }',
              '} // namespace rhi', '']
    content = '\n'.join(lines).encode()
    if not output.exists() or output.read_bytes() != content:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(content)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['sources', 'check-sources', 'verify', 'embed'])
    parser.add_argument('--directory', type=Path, required=True)
    parser.add_argument('--repo', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--tool', type=Path, required=True)
    parser.add_argument('--keys', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    try:
        emit = tool_emitter(args.tool)
        if args.action == 'sources':
            if not args.keys:
                raise ValueError('sources requires --keys')
            generate_sources(args.directory, args.repo, args.tool, args.keys)
        elif args.action == 'check-sources':
            records(args.directory, read_identity(args.directory, args.repo, 'source_identity.json'), emit)
        else:
            verified = verify_bank(args.directory, args.repo, emit)
            if args.action == 'embed':
                if not args.output:
                    raise ValueError('embed requires --output')
                embed_bank(verified, args.output)
            print(f'Native combiner bank: {len(verified)} strict current key/Cg/GXP/SDB entries verified')
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
