#!/usr/bin/env python3
"""Prints random openings that either colour can win.

Candidates need a score near zero, and self-play games at several node budgets
must be won equally often by both colours. Openings that one side always wins
would make every pair of a match split 1-1 and hide differences in strength.

Example: tools/make_openings.py build/pbrain-gobang64 -n 300 > openings.txt
"""
import argparse
import os
import random
import re
import shlex
import subprocess
from concurrent.futures import ThreadPoolExecutor

import match


def judge(args, moves):
    side = len(moves) % 2
    stones = "".join(f"{x},{y},{1 if i % 2 == side else 2}\n" for i, (x, y) in enumerate(moves))
    out = subprocess.run(shlex.split(args.engine), text=True, capture_output=True, check=True, input=(
        f"INFO rule {match.RULES[args.rule]}\nINFO timeout_turn 60000\nINFO max_node {args.nodes}\n"
        f"START {args.size}\nBOARD\n{stones}DONE\nEND\n")).stdout
    return int(re.search(r"score (-?\d+)", out)[1])


def contested(args, moves):
    wins = [0, 0]
    for nodes in args.playouts:
        limits = argparse.Namespace(size=args.size, rule=args.rule, turn=60000, match=0, grace=0, nodes=nodes, memory=100)
        winner = match.play([args.engine] * 2, moves, limits)[0]
        if winner is not None:
            wins[winner] += 1
        if max(wins) > len(args.playouts) / 2:
            return False
    return True


def balanced(args, moves):
    return abs(judge(args, moves)) <= args.window and contested(args, moves)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine")
    parser.add_argument("-n", type=int, default=300)
    parser.add_argument("--size", type=int, default=15)
    parser.add_argument("--rule", choices=match.RULES, default="freestyle")
    parser.add_argument("--plies", type=int, default=5)
    parser.add_argument("--nodes", type=int, default=100000, help="to judge the score")
    parser.add_argument("--playouts", type=int, nargs="+", default=[8000, 12000, 18000, 27000], help="nodes per move")
    parser.add_argument("--window", type=int, default=320, help="largest score, for either side, still called balanced")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("-j", "--jobs", type=int, default=max((os.cpu_count() or 2) // 2, 1))
    args = parser.parse_args()
    rng = random.Random(args.seed)
    found = 0
    with ThreadPoolExecutor(args.jobs) as pool:
        while found < args.n:
            batch = [match.random_opening(rng, args.size, args.plies) for _ in range(8 * args.jobs)]
            for moves, good in zip(batch, pool.map(lambda m: balanced(args, m), batch)):
                if good and found < args.n:
                    found += 1
                    print(" ".join(f"{x},{y}" for x, y in moves), flush=True)


if __name__ == "__main__":
    main()
