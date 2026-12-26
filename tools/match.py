#!/usr/bin/env python3
"""Plays matches between two Gomocup-protocol engines.

Every opening is played twice with colours swapped. Reports Elo with a 95%
interval and, with --sprt ELO0 ELO1, stops once either hypothesis is accepted
(alpha = beta = 0.05).

Example: tools/match.py build/pbrain-gobang64 old/pbrain-gobang64 --turn 100 -n 200
"""
import argparse
import itertools
import math
import os
import queue
import random
import re
import shlex
import subprocess
import threading
import time

DIRECTIONS = ((1, 0), (0, 1), (1, 1), (1, -1))
RULES = {"freestyle": 0, "standard": 1}
MOVE = re.compile(r"^\s*(\d+)\s*,\s*(\d+)\s*$")


class EngineError(Exception):
    pass


class Engine:
    def __init__(self, command, size, args):
        self.args = args
        self.left = args.match
        self.proc = subprocess.Popen(shlex.split(command), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.lines = queue.Queue()
        threading.Thread(target=self._pump, daemon=True).start()
        try:
            self.send(f"START {size}")
            if self.read(10) != "OK":
                raise EngineError("START was refused")
            info = {"timeout_turn": args.turn, "timeout_match": args.match, "max_memory": args.memory << 20,
                    "game_type": 1, "rule": RULES[args.rule]}
            if args.nodes:
                info["max_node"] = args.nodes
            for key, value in info.items():
                self.send(f"INFO {key} {value}")
        except EngineError:
            self.close()
            raise

    def _pump(self):
        for line in self.proc.stdout:
            self.lines.put(line.strip())
        self.lines.put(None)

    def send(self, text):
        try:
            self.proc.stdin.write(text + "\n")
            self.proc.stdin.flush()
        except OSError:
            raise EngineError("crashed") from None

    def read(self, timeout):
        deadline = time.monotonic() + timeout
        while True:
            try:
                line = self.lines.get(timeout=max(deadline - time.monotonic(), 0))
            except queue.Empty:
                raise EngineError("timed out") from None
            if line is None:
                raise EngineError("crashed")
            if line and not line.startswith(("MESSAGE", "DEBUG")):
                return line

    def move(self, *command):
        limit = self.args.turn
        if self.args.match:
            self.send(f"INFO time_left {int(self.left)}")
            limit = min(limit, self.left)
        start = time.monotonic()
        for line in command:
            self.send(line)
        reply = self.read((limit + self.args.grace) / 1000)
        self.left -= (time.monotonic() - start) * 1000
        found = MOVE.match(reply)
        if not found:
            raise EngineError(f"replied {reply!r}")
        return int(found[1]), int(found[2])

    def close(self):
        try:
            self.send("END")
            self.proc.wait(1)
        except (EngineError, subprocess.TimeoutExpired):
            self.proc.kill()
            self.proc.wait()


def longest_runs(stones, x, y):
    for dx, dy in DIRECTIONS:
        run = 1
        for sign in (1, -1):
            i, j = x + sign * dx, y + sign * dy
            while (i, j) in stones:
                run, i, j = run + 1, i + sign * dx, j + sign * dy
        yield run


def wins(stones, x, y, rule):
    return any(run == 5 if rule == "standard" else run >= 5 for run in longest_runs(stones, x, y))


def random_opening(rng, size, plies):
    """Stones scattered around the centre, without three in a row for either side."""
    while True:
        lo = size // 2 - 3
        cells = rng.sample([(x, y) for x in range(lo, lo + 7) for y in range(lo, lo + 7)], plies)
        sides = set(cells[::2]), set(cells[1::2])
        if all(max(longest_runs(s, *c)) < 3 for s in sides for c in s):
            return cells


def play(commands, opening, args):
    """commands[0] plays the first, third, ... stone. Returns (winner or None, reason, moves)."""
    moves = list(opening)
    engines = []
    side = 0
    try:
        for side in (0, 1):
            engines.append(Engine(commands[side], args.size, args))
        started = [False, False]
        stones = set(moves[::2]), set(moves[1::2])
        while len(moves) < args.size ** 2:
            side = len(moves) % 2
            if started[side]:
                command = [f"TURN {moves[-1][0]},{moves[-1][1]}"]
            elif not moves:
                command = ["BEGIN"]
            else:
                command = ["BOARD", *(f"{x},{y},{1 if i % 2 == side else 2}" for i, (x, y) in enumerate(moves)), "DONE"]
            started[side] = True
            x, y = engines[side].move(*command)
            if not (0 <= x < args.size and 0 <= y < args.size) or (x, y) in stones[0] | stones[1]:
                raise EngineError(f"played illegal move {x},{y}")
            moves.append((x, y))
            stones[side].add((x, y))
            if wins(stones[side], x, y, args.rule):
                return side, "five", moves
        return None, "board full", moves
    except EngineError as error:
        return 1 - side, str(error), moves
    finally:
        for engine in engines:
            engine.close()


def elo(score):
    score = min(max(score, 1e-6), 1 - 1e-6)
    return -400 * math.log10(1 / score - 1)


def statistics(pairs):
    """Mean score and its standard error, from pair scores in 0..1.

    Pairs, not games, are the independent samples: both games share an opening.
    """
    n = len(pairs)
    mean = sum(pairs) / n
    # Half a virtual win and loss keep the variance from collapsing to zero.
    variance = (sum((p - mean) ** 2 for p in pairs) + 0.5 * ((1 - mean) ** 2 + mean ** 2)) / (n + 1)
    return mean, math.sqrt(variance / n)


def llr(pairs, elo0, elo1):
    """Log-likelihood ratio of elo1 over elo0 (normal approximation)."""
    s0, s1 = (1 / (1 + 10 ** (-e / 400)) for e in (elo0, elo1))
    mean, error = statistics(pairs)
    return (s1 - s0) * (2 * mean - s0 - s1) / (2 * error ** 2)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine_a")
    parser.add_argument("engine_b")
    parser.add_argument("-n", "--pairs", type=int, default=50, help="maximum number of game pairs")
    parser.add_argument("--size", type=int, default=15)
    parser.add_argument("--rule", choices=RULES, default="freestyle")
    parser.add_argument("--turn", type=int, default=100, help="ms per move")
    parser.add_argument("--match", type=int, default=0, help="ms per game and side, 0 for no limit")
    parser.add_argument("--grace", type=int, default=50, help="ms of overrun tolerated")
    parser.add_argument("--nodes", type=int, default=0, help="node limit (this project's engine only)")
    parser.add_argument("--memory", type=int, default=350, help="MB")
    parser.add_argument("--openings", help="file with one opening per line, as from tools/make_openings.py")
    parser.add_argument("--plies", type=int, default=5, help="stones in each random opening")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("-j", "--jobs", type=int, default=max((os.cpu_count() or 2) // 2, 1),
                        help="games at a time; only one engine of a game thinks at once")
    parser.add_argument("--sprt", type=float, nargs=2, metavar=("ELO0", "ELO1"))
    parser.add_argument("--save", help="append game records to this file")
    args = parser.parse_args()

    rng = random.Random(args.seed)
    todo = queue.Queue()
    if args.openings:
        with open(args.openings) as f:
            openings = [[tuple(map(int, move.split(","))) for move in line.split()] for line in f if line.strip()]
        rng.shuffle(openings)
        if len(openings) < args.pairs:
            parser.error(f"only {len(openings)} openings for {args.pairs} pairs")
    else:
        openings = (random_opening(rng, args.size, args.plies) for _ in range(args.pairs))
    for opening in itertools.islice(openings, args.pairs):
        todo.put(opening)
    lock, stop = threading.Lock(), threading.Event()
    pairs, tally, forfeits = [], [0, 0, 0], {}
    bound = math.log(0.95 / 0.05)
    names = "A", "B"

    def worker():
        while not stop.is_set():
            try:
                opening = todo.get_nowait()
            except queue.Empty:
                return
            total, records = 0.0, []
            for a_side in (0, 1):
                commands = [args.engine_a, args.engine_b][::1 if a_side == 0 else -1]
                winner, reason, moves = play(commands, opening, args)
                result = 2 if winner is None else 0 if winner == a_side else 1  # A, B, draw
                total += (1, 0, 0.5)[result]
                records.append((a_side, result, reason, moves))
            with lock:
                if stop.is_set():
                    return
                pairs.append(total / 2)
                for a_side, result, reason, moves in records:
                    tally[result] += 1
                    if reason not in ("five", "board full"):
                        key = f"{names[1 - result]} {reason}"
                        forfeits[key] = forfeits.get(key, 0) + 1
                    if args.save:
                        with open(args.save, "a") as f:
                            f.write(f"first={names[a_side]} result={('A', 'B', 'draw')[result]} reason={reason!r} "
                                    f"{args.rule} {args.size} " + " ".join(f"{x},{y}" for x, y in moves) + "\n")
                mean, error = statistics(pairs)
                text = (f"{sum(tally)} games: A {tally[0]}  B {tally[1]}  draws {tally[2]}  "
                        f"Elo {elo(mean):+.0f} [{elo(mean - 1.96 * error):+.0f}, {elo(mean + 1.96 * error):+.0f}]")
                if args.sprt:
                    ratio = llr(pairs, *args.sprt)
                    text += f"  LLR {ratio:+.2f} ({-bound:.2f}, {bound:.2f})"
                    if abs(ratio) >= bound and len(pairs) >= 10:
                        text += f"  accepted: Elo {'>=' if ratio > 0 else '<='} {args.sprt[ratio > 0]:g}"
                        stop.set()
                text += f"  split pairs {sum(p == 0.5 for p in pairs) / len(pairs):.0%}"
                if len(pairs) % 10 == 0 or stop.is_set() or len(pairs) == args.pairs:
                    print(text, flush=True)

    threads = [threading.Thread(target=worker) for _ in range(args.jobs)]
    try:
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    except KeyboardInterrupt:
        stop.set()
    for reason, count in sorted(forfeits.items()):
        print(f"forfeit: {reason} ({count})")


if __name__ == "__main__":
    main()
