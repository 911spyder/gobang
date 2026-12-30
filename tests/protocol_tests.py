"""Talks to the engine binary the way a Gomocup manager does."""
import re
import subprocess
import sys
import unittest

ENGINE = sys.argv.pop(1)
MOVE = re.compile(r"^\d+,\d+$")


def talk(*lines, newline="\n"):
    out = subprocess.run([ENGINE], input=newline.join(lines) + newline, text=True,
                         capture_output=True, timeout=30, check=True).stdout
    return [l for l in out.splitlines() if not l.startswith("MESSAGE")]


FAST = "INFO timeout_turn 100"


class ProtocolTests(unittest.TestCase):
    def test_begin_and_turn(self):
        out = talk(FAST, "START 20", "BEGIN", "TURN 9,9", "END")
        self.assertEqual(out[:2], ["OK", "10,10"])
        self.assertRegex(out[2], MOVE)
        self.assertNotIn(out[2], ("9,9", "10,10"))

    def test_crlf(self):
        self.assertEqual(talk("START 15", "BEGIN", "END", newline="\r\n"), ["OK", "7,7"])

    def test_about(self):
        self.assertIn('name="', talk("ABOUT")[0])

    def test_board_wins(self):
        stones = [f"{x},5,1" for x in range(4)] + [f"{x},7,2" for x in range(4)]
        self.assertEqual(talk("START 15", "BOARD", *stones, "DONE", "END"), ["OK", "4,5"])

    def test_standard_rule_avoids_overline(self):
        # Row 5: XXX.XX makes six; the real five is completed at (4,9).
        stones = [f"{x},5,1" for x in (0, 1, 2, 4, 5)] + [f"{x},9,1" for x in range(4)]
        stones += [f"{x},{y},2" for x, y in ((0, 0), (3, 0), (6, 0), (9, 0), (12, 0), (0, 12), (3, 12), (6, 12), (9, 12))]
        for order in (("INFO rule 1", "START 15"), ("START 15", "INFO rule 1")):
            self.assertEqual(talk(*order, "BOARD", *stones, "DONE")[-1], "4,9")

    def test_errors(self):
        for lines in (["START 3"], ["START 50"], ["TURN 1,1"], ["RECTSTART 10,20"]):
            self.assertTrue(talk(*lines)[0].startswith("ERROR"), lines)
        out = talk(FAST, "START 15", "BEGIN", "TURN 7,7", "TURN 99,0", "TURN x", "FOO")
        self.assertTrue(all(l.startswith("ERROR") for l in out[2:5]), out)
        self.assertTrue(out[5].startswith("UNKNOWN"))

    def test_no_time_left(self):
        four = ["7,7,{0}", "0,0,{1}", "7,8,{0}", "0,2,{1}", "7,9,{0}", "0,4,{1}", "7,10,{0}", "7,6,{1}"]
        three = ["7,7,1", "0,0,2", "7,8,1", "0,2,2", "7,9,1", "0,4,2"]
        cases = (([c.format(2, 1) for c in four], ["7,11"]),  # block a four
                 ([c.format(1, 2) for c in four], ["7,11"]),  # complete five
                 (three, ["7,6", "7,10"]),                    # make an open four
                 (["7,7,1", "8,8,2"], None))                  # anything legal
        for stones, expected in cases:
            for left in (0, 1, 10, 33, 40):
                run = subprocess.run([ENGINE], input="\n".join(["START 15", "INFO timeout_turn 1000", "INFO timeout_match 15000",
                                                                f"INFO time_left {left}", "BOARD", *stones, "DONE", "END", ""]),
                                     text=True, capture_output=True, timeout=30)
                self.assertEqual(run.returncode, 0)
                move = run.stdout.split()[-1]
                self.assertRegex(move, r"^\d+,\d+$")
                if expected:
                    self.assertIn(move, expected)

    def test_network_fits_the_board(self):
        for size, rule, name in ((15, 0, "freestyle15"), (20, 0, "freestyle20"), (15, 1, "standard15"), (20, 1, "none")):
            for order in ((f"START {size}", f"INFO rule {rule}"), (f"INFO rule {rule}", f"START {size}")):
                out = subprocess.run([ENGINE], input="\n".join([FAST, *order, "BOARD", "7,7,1", "8,8,2", "DONE", ""]),
                                     text=True, capture_output=True, timeout=30, check=True).stdout
                self.assertRegex(out, rf"(?m)^MESSAGE depth .* net {name}$")

    def test_restart_and_takeback(self):
        self.assertEqual(talk("START 15", "BEGIN", "TAKEBACK 7,7", "BEGIN", "RESTART", "BEGIN"),
                         ["OK", "7,7", "OK", "7,7", "OK", "7,7"])


if __name__ == "__main__":
    unittest.main()
