"""Tests the referee and statistics of tools/match.py."""
import pathlib
import random
import sys
import types
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "tools"))
import match  # noqa: E402

BOT = """import sys
moves = iter(%r)
for line in sys.stdin:
    w = line.split()
    if w[0] == 'START': print('OK', flush=True)
    elif w[0] in ('BEGIN', 'TURN', 'DONE'): print(next(moves), flush=True)
    elif w[0] == 'END': break
"""


def bot(*moves):
    import shlex
    return shlex.join([sys.executable, "-c", BOT % (list(moves),)])


ARGS = types.SimpleNamespace(size=15, rule="freestyle", turn=5000, match=0, grace=0, nodes=0, memory=100)


class MatchTests(unittest.TestCase):
    def test_overline(self):
        row = {(x, 0) for x in range(6)}
        self.assertTrue(match.wins(row, 2, 0, "freestyle"))
        self.assertFalse(match.wins(row, 2, 0, "standard"))
        self.assertTrue(match.wins({(i, 9 - i) for i in range(5)}, 4, 5, "standard"))

    def test_winner(self):
        first, second = bot(*(f"{x},0" for x in range(5))), bot(*(f"{x},9" for x in range(5)))
        winner, reason, moves = match.play([first, second], [], ARGS)
        self.assertEqual((winner, reason, len(moves)), (0, "five", 9))

    def test_illegal_move_and_crash_forfeit(self):
        self.assertEqual(match.play([bot("1,1"), bot("1,1")], [], ARGS)[0], 0)
        self.assertEqual(match.play([bot("1,1"), bot()], [], ARGS)[:2], (0, "crashed"))

    def test_statistics(self):
        self.assertAlmostEqual(match.elo(0.5), 0)
        self.assertGreater(match.llr([1, 1, 0.5, 1] * 10, 0, 20), 0)
        self.assertLess(match.llr([0, 0.5, 0, 0.5] * 10, 0, 20), 0)

    def test_openings(self):
        rng = random.Random(1)
        for _ in range(100):
            self.assertEqual(len(set(match.random_opening(rng, 15, 6))), 6)


if __name__ == "__main__":
    unittest.main()
