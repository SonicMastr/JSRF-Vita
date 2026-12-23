#!/usr/bin/env python3
"""Cuts the parts of Jet2's host/sound.cpp the audio harness needs into a header in the build folder.

The harness must load the effects image exactly as the game's host does (decode the effects' code with their keys,
place code and state, hand the reverb its parameters). Those functions are inside sound.cpp's anonymous namespace,
in a file that needs a Windows audio device, and Jet2 has no licence, so nothing of it may be copied into this
repository. This script therefore reads the user's clone and writes the cut into the build folder.

Usage: extract_from_jet2.py <Jet2 clone> <output header>
"""
import sys
from pathlib import Path


def cut(text, first, end):
    """The text from the line containing `first` up to, not including, the line containing `end`."""
    start = text.index(first)
    start = text.rindex('\n', 0, start) + 1
    stop = text.index(end, start)
    stop = text.rindex('\n', 0, stop) + 1
    return text[start:stop]


def main():
    source = (Path(sys.argv[1]) / 'host' / 'sound.cpp').read_text(encoding='utf-8').replace('\r\n', '\n')
    parts = [
        '// Generated from the Jet2 clone by extract_from_jet2.py. Not to be committed.\n',
        cut(source, 'struct I3dl2Listener {', 'struct I3dl2Buffer {'),
        cut(source, 'struct ReverbParams {', '// DSBUFFERDESC and DSMIXBINS'),
        cut(source, 'I3dl2Listener s_listenerI3dl2 =', 'DWORD s_listenerMask;'),
        # the global processor, the image download and the reverb's mathematics
        cut(source, '// ---------------------------------------------------------------- the global processor',
            'float Magnitude(const Vector3 & v)'),
        # what the host does to the reverb when the game commits a listener's properties, which it finds in the global
        # of this name: a function of ours around the lines, with a parameter in its place
        'inline void ApplyReverb(const I3dl2Listener & s_listenerI3dl2) {\n',
        cut(source, 'ReverbCalculate(s_reverb, s_listenerI3dl2);', 'HostEvent("sound: reverb room'),
        '}\n',
    ]
    Path(sys.argv[2]).write_text('\n'.join(parts), encoding='utf-8')


if __name__ == '__main__':
    main()
