"""The functions the link wraps (build/link.py) and the port's __wrap_ functions are the same ones: a name missing in the
list leaves its __wrap_ function unused, without a word from the linker."""
import re
import sys
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PORT / 'build'))
import link   # noqa: E402

HEAP = {'malloc', 'free', 'calloc', 'realloc'}   # Jet2's host/crt.cpp


class WrappedFunctions(unittest.TestCase):
    def test_the_list_names_the_wrap_functions_of_the_platform_layer(self):
        defined = set()
        for path in (PORT / 'platform' / 'src').rglob('*.cpp'):
            defined |= set(re.findall(r'^\w[\w *]*\b__wrap_(\w+)\([^;]*\{$', path.read_text(encoding='utf-8'), re.M))
        self.assertEqual(defined, set(link.WRAPPED) - HEAP)
        self.assertIn('pte_osSemaphoreCancellablePend', defined)


if __name__ == '__main__':
    unittest.main()
