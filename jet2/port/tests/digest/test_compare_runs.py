"""Tests of digest/compare_runs.py on made-up digest lines (no log of a real run is committed)."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'digest'))

from compare_runs import compare, read_run  # noqa: E402


def frame(tick, draws, shape, constants, vertices):
    whole = f'{shape}{constants}{vertices}'   # stands for the frame's whole hash: it changes with every part
    return (f'[  1.000] digest tick {tick} frame {tick} draws {draws} hash {whole} shape {shape} '
            f'constants {constants} vertices {vertices}')


def detail(draw, vertex, pixel='9090', indices=6, shape='aa', vertices='bb'):
    return (f'[  1.000] digest detail frame 7 draw {draw} indices {indices} shape {shape} vertices {vertices} '
            f'pixel {pixel} vertex {vertex}')


def run(load_shift, flyover_at, phase, loading=range(100, 110), flyover_frames=5):
    """A run whose loading screen is `load_shift` ticks late and whose flyover starts at tick `flyover_at`; `phase`
    is the value of the one register that kept running during the load."""
    lines = [frame(tick + load_shift, 3, 's', 'c', f'v{tick}') for tick in loading]
    lines += [frame(flyover_at + i, 300 + i, f's{i}', f'c{i}{phase}', f'v{i}') for i in range(flyover_frames)]
    lines += [detail(0, 'e9d8'), detail(1, 'e9' + phase), detail(2, 'e9d8')]
    return read_run(lines)


class CompareRunsTests(unittest.TestCase):
    def test_two_runs_of_one_build_agree_once_aligned(self):
        report = compare(run(0, 500, 'aa'), run(2, 517, 'bb'), align_from=200, align_draws=200)
        self.assertEqual(report['before_shift'], 2)
        self.assertEqual(report['before'], {'frames': 10, 'hash': 10})
        self.assertEqual(report['starts'], (500, 517))
        self.assertEqual(report['aligned'], {'frames': 5, 'draws': 5, 'shape': 5, 'vertices': 5, 'constants': 0})
        self.assertEqual(report['detail_draws'], (3, 3))
        self.assertEqual(report['detail_differing'], {'indices': 0, 'shape': 0, 'vertices': 0, 'pixel': 0})
        # one draw differs, in register 1 of its 2-register block
        self.assertEqual(report['vertex_registers'], {(2, (1,)): 1})
        self.assertTrue(report['same_frames'])

    def test_a_changed_draw_is_not_the_same_frames(self):
        changed = run(0, 500, 'aa')
        changed['frames'][502] = (302, 'other', 'sX', 'c2aa', 'v2')
        report = compare(run(0, 500, 'aa'), changed, align_from=200, align_draws=200)
        self.assertEqual(report['aligned']['shape'], 4)
        self.assertFalse(report['same_frames'])

    def test_a_changed_vertex_buffer_is_not_the_same_frames(self):
        changed = run(0, 500, 'aa')
        changed['frames'][503] = (303, 'other', 's3', 'c3aa', 'vX')
        self.assertFalse(compare(run(0, 500, 'aa'), changed, align_from=200, align_draws=200)['same_frames'])

    def test_a_loading_frame_that_differs_under_every_shift_is_not_the_same_frames(self):
        changed = run(0, 500, 'aa')
        changed['frames'][104] = (3, 'other', 's', 'c', 'vX')
        report = compare(run(0, 500, 'aa'), changed, align_from=200, align_draws=200)
        self.assertEqual(report['before'], {'frames': 10, 'hash': 9})
        self.assertFalse(report['same_frames'])

    def test_a_pixel_constant_or_a_shape_of_the_detailed_frame_counts(self):
        a, b = run(0, 500, 'aa'), run(0, 500, 'aa')
        b['detail'][1]['pixel'] = '9191'
        self.assertEqual(compare(a, b, align_from=200, align_draws=200)['detail_differing']['pixel'], 1)
        self.assertFalse(compare(a, b, align_from=200, align_draws=200)['same_frames'])

    def test_a_run_without_the_scene_cannot_be_compared(self):
        with self.assertRaisesRegex(ValueError, 'no frame with 200 draws'):
            compare(run(0, 500, 'aa'), read_run([frame(100, 3, 's', 'c', 'v')]), align_from=200, align_draws=200)

    def test_lines_that_are_not_digest_lines_are_skipped(self):
        got = read_run(['[  0.3] calls: mode thread', frame(5, 1, 's', 'c', 'v'), 'digest lines: 3'])
        self.assertEqual(list(got['frames']), [5])
        self.assertEqual(got['detail'], [])


if __name__ == '__main__':
    unittest.main()
