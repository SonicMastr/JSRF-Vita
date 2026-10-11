"""Generate/verify/embed a private NV2A-to-GXM vertex bank. Never commit its output."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

ARGUMENTS = ['-O1', '-nofastmath', '-bestprecision', '-nofastint', '-Werror']
# Changes to the decoder, shared lowering or native RHI tail invalidate the
# bank. Regeneration also compares actual source, catching a stale host tool.
EMITTER_FILES = [
    'tools/gxm/vertex_bank_tool.cpp', 'libs/rhi/src/gxm/vertex_bank.cpp',
    'libs/rhi/src/gxm/vertex_bank.h', 'libs/xshader/src/decode.cpp',
    'libs/xshader/src/glsl_vertex.cpp', 'libs/xshader/src/nv2a_ops.h',
    'libs/xshader/include/xshader/xshader.h', 'libs/xshader/include/xshader/gpu_vertex.h',
    'libs/xshader/include/xshader/glsl_vertex.h', 'libs/xshader/include/xshader/cg_vertex.h',
    'libs/xshader/include/xshader/vertex_math.h']


def sha(data):
    return hashlib.sha256(data).hexdigest()


def emitter_digest(repo):
    result = hashlib.sha256()
    for name in EMITTER_FILES:
        result.update(name.encode() + b'\0')
        result.update((repo / name).read_bytes())
        result.update(b'\0')
    return result.hexdigest()


def digest(value):
    return isinstance(value, str) and re.fullmatch('[a-fA-F0-9]{64}', value) is not None


def microcode(data):
    if len(data) < 4 or len(data) % 4:
        raise ValueError('invalid complete microcode byte length')
    values = struct.unpack('<' + 'I'*(len(data)//4), data)
    if values[0]&65535 != 0x2078 or not values[0]>>16 or len(values) != 1+4*(values[0]>>16):
        raise ValueError('invalid complete microcode header length')
    return values


def read_identity(directory, repo, filename):
    value = json.loads((directory / filename).read_text(encoding='utf-8'))
    if not isinstance(value, dict) or type(value.get('schema')) is not int or value['schema'] != 1:
        raise ValueError('unsupported native vertex identity schema')
    if value.get('kind') != 'nv2a-gxm-vertices' or not digest(value.get('generator_sha256')):
        raise ValueError('missing native vertex generator identity')
    if value.get('emitter_sha256') != emitter_digest(repo):
        raise ValueError('stale native vertex emitter; regenerate and recompile bank')
    return value


def records(directory, identity):
    items = identity.get('shaders')
    if not isinstance(items, list) or not items:
        raise ValueError('empty native vertex bank')
    names, codes, result = set(), set(), []
    for item in items:
        if not isinstance(item, dict):
            raise ValueError('invalid native vertex record')
        name = item.get('name')
        if not isinstance(name, str) or not re.fullmatch('vertex_[0-9]+', name) or name in names:
            raise ValueError('invalid or duplicate native vertex name')
        names.add(name)
        data = {}
        files = [('words', 'words_sha256'), ('vert.cg', 'source_sha256')]
        if 'gxp_sha256' in item:
            files += [('vert.gxp', 'gxp_sha256'), ('vert.sdb', 'sdb_sha256')]
        for suffix, field in files:
            content = (directory / (name+'.'+suffix)).read_bytes()
            if not content and suffix == 'words':
                raise ValueError('empty microcode')
            if not content or not digest(item.get(field)) or sha(content) != item[field].lower():
                raise ValueError(name+': '+suffix+' digest differs')
            data[suffix] = content
        values = microcode(data['words'])
        if type(item.get('word_count')) is not int or item['word_count'] != len(values):
            raise ValueError(name+': microcode word count differs')
        if data['words'] in codes:
            raise ValueError('duplicate native vertex microcode')
        codes.add(data['words'])
        result.append((item, data))
    return result


def verify_bank(directory, repo, emit):
    try:
        identity = read_identity(directory, repo, 'identity.json')
        if (identity.get('arguments') != ARGUMENTS or identity.get('profile') != 'sce_vp_psp2' or
                not digest(identity.get('compiler_sha256')) or
                not isinstance(identity.get('compiler_version'), str) or not identity['compiler_version'].strip()):
            raise ValueError('native vertex compiler identity/profile differs')
        verified = records(directory, identity)
        for item, data in verified:
            if 'vert.gxp' not in data or 'vert.sdb' not in data:
                raise ValueError('missing native vertex GXP/SDB identity')
            if emit(data['words']) != data['vert.cg']:
                raise ValueError(item['name']+': source differs from current emitter')
        return verified
    except (OSError, json.JSONDecodeError, subprocess.CalledProcessError) as error:
        raise ValueError('invalid native vertex bank: '+str(error)) from error


def tool_emitter(tool):
    def emit(data):
        with tempfile.TemporaryDirectory(prefix='jsrf-gxm-emit-') as temporary:
            root = Path(temporary)
            words, source = root/'program.words', root/'program.cg'
            words.write_bytes(data)
            subprocess.run([str(tool), '--emit', str(words), str(source)], check=True, capture_output=True)
            return source.read_bytes()
    return emit


def embed_bank(verified, output):
    lines = ['// Generated privately; never commit or distribute.',
             '#include <rhi/gxm_vertex_bank.h>', 'namespace rhi { namespace {']
    for index, (_, data) in enumerate(verified):
        values = microcode(data['words'])
        lines.append(f'const uint32_t words_{index}[] = {{'+','.join(f'0x{x:08x}u' for x in values)+'};')
        lines.append(f'alignas(16) const uint8_t gxp_{index}[] = {{'+','.join(str(x) for x in data['vert.gxp'])+'};')
    lines.append('const GxmVertexBankEntry entries[] = {')
    for index in range(len(verified)):
        lines.append(f'{{words_{index},sizeof words_{index}/4,gxp_{index},sizeof gxp_{index}}},')
    lines += ['};', '} // namespace',
              'GxmVertexBank compiled_gxm_vertex_bank() { return {entries,sizeof entries/sizeof entries[0]}; }',
              '} // namespace rhi', '']
    text = '\n'.join(lines).encode()
    if not output.exists() or output.read_bytes() != text:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(text)


def generate_sources(directory, repo, tool, xbe):
    directory.mkdir(parents=True, exist_ok=True)
    # A failed scan must not leave a previous compiled identity available.
    for filename in ['identity.json', 'source_identity.json']:
        (directory / filename).unlink(missing_ok=True)
    scan = subprocess.run([str(tool), '--scan', str(xbe), str(directory)], check=True, capture_output=True, text=True)
    print(scan.stderr.strip())
    entries = []
    for name in scan.stdout.splitlines():
        if not re.fullmatch('vertex_[0-9]+', name):
            raise ValueError('invalid generator output name')
        words, source = (directory/(name+'.words')).read_bytes(), (directory/(name+'.vert.cg')).read_bytes()
        entries.append({'name': name, 'word_count': len(microcode(words)),
                        'words_sha256': sha(words), 'source_sha256': sha(source)})
    identity = {'schema': 1, 'kind': 'nv2a-gxm-vertices', 'generator_sha256': sha(tool.read_bytes()),
                'emitter_sha256': emitter_digest(repo), 'shaders': entries}
    records(directory, identity)
    (directory/'source_identity.json').write_text(json.dumps(identity, indent=2)+'\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['sources', 'verify', 'embed', 'check-sources'])
    parser.add_argument('--directory', required=True, type=Path)
    parser.add_argument('--repo', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--tool', type=Path)
    parser.add_argument('--xbe', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    try:
        if args.action == 'check-sources':
            records(args.directory, read_identity(args.directory,args.repo,'source_identity.json'))
            print('Native vertex source digests and current emitter identity match')
            return 0
        if not args.tool:
            raise ValueError('--tool requires a current host gxm_vertex_generator')
        if args.action == 'sources':
            if not args.xbe:
                raise ValueError('sources requires --xbe')
            generate_sources(args.directory,args.repo,args.tool,args.xbe)
        else:
            verified = verify_bank(args.directory,args.repo,tool_emitter(args.tool))
            if args.action == 'embed':
                if not args.output:
                    raise ValueError('embed requires --output')
                embed_bank(verified,args.output)
            print(f'Native vertex bank: {len(verified)} strict current microcode/Cg/GXP/SDB entries verified')
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
