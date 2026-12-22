"""The names Jet2's virtual_aliases() needs from JSRF/aliases.asm, without llvm-undname (not on this machine).

virtual_aliases() only acts on aliases that are `public: virtual ... __stdcall Class::Method(...)`. In aliases.asm
those are MSVC's `?Method@Class@@UAG...`, and today each is a QueryInterface of a factory class. Another shape
stops the build, so a change of Jet2's is noticed."""
import re

ALIAS = re.compile(r'^ALIAS\s*<(\?[^>]+)>\s*=\s*<(\?[^>]+)>', re.M)
QUERY_INTERFACE = re.compile(r'\?QueryInterface@(\w+)@@UAGJPBU_GUID@@PAPAX@Z$')


def demangled(msvc):
    match = QUERY_INTERFACE.match(msvc)
    if match:
        return f'public: virtual long __stdcall {match.group(1)}::QueryInterface(struct _GUID const *, void * *)'
    if '@@UAG' in msvc:
        raise SystemExit(f'virtual aliases: {msvc} is a virtual __stdcall alias this build cannot read')
    return msvc


def alias_pairs(paths):
    text = (paths.source / 'JSRF' / 'aliases.asm').read_text(encoding='latin-1')
    return [((alias, target), demangled(alias), demangled(target) if QUERY_INTERFACE.match(target) else
             re.sub(r'^\?(\w+)@(\w+)@@.*', r'\2::\1()', target))
            for alias, target in ALIAS.findall(text)]


def write(build, paths):
    build.alias_pairs = lambda: alias_pairs(paths)
    build.virtual_aliases()
