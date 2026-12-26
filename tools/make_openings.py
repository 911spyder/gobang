#!/usr/bin/env python3
"""Prints random openings that an engine judges to be balanced.

Matches need balanced openings: if one side is already winning, both games of a
pair go to that side, and the pair says nothing about the engines.

Use the strongest engine available as the judge. A weak one does not notice
that a position is already lost. (Openings judged by an early version of our own
engine turned out to be lost for one side about two times out of three.)

Every candidate gets a quick look first, and the survivors a longer one. The
window is in the judge's own score units.

Example, with Rapfi as the judge:
    tools/make_openings.py /path/to/rapfi.sh --window 120 -n 200 > openings.txt
"""
import argparse
import os
import random
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import match

# "score 12" is our own output; "Eval 12", "Eval +M9" and "Eval -M8" are Rapfi's.
SCORE = re.compile(r"(?:score|Eval) ([+-]?M?\d+)")


def judge(args, moves, ms):
    """Score for the side to move after `ms` of thought; None for a forced win or loss."""
    side = len(moves) % 2
    stones = "".join(f"{x},{y},{1 if i % 2 == side else 2}\n" for i, (x, y) in enumerate(moves))
    engine = subprocess.Popen(shlex.split(args.judge), text=True, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    engine.stdin.write(f"START {args.size}\nINFO timeout_turn {ms}\nINFO rule {match.RULES[args.rule]}\n"
                       f"BOARD\n{stones}DONE\n")
    engine.stdin.flush()
    score = None
    for line in engine.stdout:
        found = SCORE.findall(line)
        if found:
            score = found[-1]
        if match.MOVE.match(line):
            break
    # Only now: some engines read ahead and stop thinking as soon as they see END.
    engine.stdin.write("END\n")
    engine.stdin.close()
    engine.stdout.read()
    engine.wait()
    return None if score is None or "M" in score or abs(int(score)) >= 29000 else int(score)


def balanced(args, moves):
    for ms, window in ((args.ms // 10, 2 * args.window), (args.ms, args.window)):
        score = judge(args, moves, ms)
        if score is None or abs(score) > window:
            return False
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("judge", help="command that starts the judging engine")
    parser.add_argument("-n", type=int, default=200)
    parser.add_argument("--size", type=int, default=15)
    parser.add_argument("--rule", choices=match.RULES, default="freestyle")
    parser.add_argument("--plies", type=int, default=5)
    parser.add_argument("--ms", type=int, default=500, help="time for the longer look")
    parser.add_argument("--window", type=int, default=120, help="largest score, for either side, still called balanced")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("-j", "--jobs", type=int, default=max((os.cpu_count() or 2) // 2, 1))
    args = parser.parse_args()
    rng = random.Random(args.seed)
    found = tried = 0
    with ThreadPoolExecutor(args.jobs) as pool:
        while found < args.n:
            batch = [match.random_opening(rng, args.size, args.plies) for _ in range(8 * args.jobs)]
            for moves, good in zip(batch, pool.map(lambda m: balanced(args, m), batch)):
                tried += 1
                if good and found < args.n:
                    found += 1
                    print(" ".join(f"{x},{y}" for x, y in moves), flush=True)
    print(f"kept {found} of {tried} candidates", file=sys.stderr)


if __name__ == "__main__":
    main()
