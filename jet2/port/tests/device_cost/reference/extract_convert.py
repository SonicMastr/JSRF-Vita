"""Takes host/textures.cpp's Unswizzle and Convert out of the user's Jet2 clone into a file of its own, outside the
repository, so that compare_convert.cpp can run them beside jet2/port/gxm/xbox_texels.cpp.

    python3 extract_convert.py <Jet2 clone> <file to write>

Jet2 has no licence: nothing of it is kept in this repository, so the file may not be written inside it."""
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[5]

PRELUDE = '''// Written by jet2/port/tests/device_cost/reference/extract_convert.py from the Jet2 clone.
#include <stdint.h>
#include <string.h>
#include <vector>
typedef uint32_t DWORD;
typedef unsigned int UINT;
'''

# What Create() does for a level of a swizzled texture that is not compressed.
WRAPPER = '''
void jet2_convert_level(unsigned format, const uint8_t * src, unsigned width, unsigned height, unsigned bytes,
                        uint32_t * out) {
	std::vector<uint8_t> linear((size_t)width * height * bytes);
	Unswizzle(src, linear.data(), width, height, 1, bytes);
	for (UINT y = 0; y < height; y++)
		Convert(format, linear.data() + (size_t)y * width * bytes, out + (size_t)y * width, width);
}
'''


def extract(source):
    start = source.index('// Swizzled textures interleave')
    end = source.index('static uint64_t Hash(', start)
    return PRELUDE + source[start:end] + WRAPPER


def main():
    clone, out = Path(sys.argv[1]), Path(sys.argv[2]).resolve()
    if REPOSITORY in out.parents:
        raise SystemExit(f'extract_convert: {out} is inside the repository')
    source = (clone / 'host' / 'textures.cpp').read_text(encoding='utf-8')
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(extract(source), encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
