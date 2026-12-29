#!/usr/bin/env python3
"""Trains the evaluation network (src/net.h) on positions from `tuner export`.

    tools/train_net.py PREFIX OUTPUT.bin [--epochs N] ...     needs PyTorch and numpy

What the network computes, for each player's point of view:
    cell  = sum over the 4 directions of table[line pattern]       (DIM numbers per empty cell)
    total = sum over all empty cells of clip(cell, 0, 1)
and then, for the side to move:
    local = sum over the regions, 3x3 cells each, of relu(layer(own total there, opponent's total there))
    log-odds of winning = static evaluation + head(local, own total, opponent's total)

The table has a row for each possible line pattern: the 5 cells to either side. Rows are not free
parameters. A small network ("mapper") computes them from the pattern, so that patterns that never
occurred in training still get sensible values. The engine only needs the finished table.

Reading a line backwards gives the same row, and all four directions share the table, so mirrored
and rotated boards get exactly the same evaluation (if the size is a multiple of 3).
"""
import argparse
import math
import struct
import time

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

REACH = 5
EVAL_SCALE = 1600  # as in src/eval.h
MATE_BOUND = 29000  # as in src/search.h
CELL_SCALE = 1016  # integer units per 1.0 in the table: 8 * 127
TABLE_LIMIT = 7.8  # at most 32767 / CELL_SCALE / 4
TOTAL_SCALE = 1 / 8  # as in src/net.cpp
INPUT_GAIN = 4  # further scaling of the head's inputs, for training only; found by experiment
REGION = 3  # width of a region in cells
REGION_GAIN = 12.5 / REGION**2  # these two keep the regions' numbers in a range that trains well
LOCAL_GAIN = 0.09
MAGIC = 0x324E4247


def load(path, size):
    record = np.dtype([("eval", "<i2"), ("score", "<i2"), ("result", "<f4"), ("cells", "i1", size * size)])
    return np.fromfile(path, record)


def half_lines():
    """All ways to fill the 5 cells on one side, nearest first. The commonest, those with the fewest
    stones, come first, so that the rows the engine needs most are close together in memory."""
    side, sides = [()], []
    for length in range(REACH + 1):  # cells on the board; the rest is off it
        sides += [s + (3,) * (REACH - length) for s in side]
        side = [s + (v,) for s in side for v in (0, 1, 2)]
    return sorted(sides, key=lambda s: (sum(v != 0 for v in s), s))


def all_patterns():
    """(rows x 10 cells, map from base-4 key to row). 0 empty, 1 own, 2 opponent, 3 off the board.

    The pair of half lines a <= b has row b * (b + 1) / 2 + a. Keys that cannot occur get row 0."""
    sides = half_lines()
    rows, index = [], np.zeros(4 ** (2 * REACH), np.int64)
    key = lambda s: sum(v << 2 * i for i, v in enumerate(s))
    for b in range(len(sides)):
        for a in range(b + 1):
            ka, kb = key(sides[a]), key(sides[b])
            index[ka | kb << 10] = index[kb | ka << 10] = len(rows)
            rows.append(sides[a] + sides[b])
    return np.array(rows), index


class Net(nn.Module):
    def __init__(self, size, dim, hidden, local):
        super().__init__()
        self.size, self.dim = size, dim
        sides = half_lines()
        self.register_buffer("halves", F.one_hot(torch.tensor(sides), 4).float().flatten(1))
        pairs = torch.tril_indices(len(sides), len(sides))  # row by row, so in the order of the table
        self.register_buffer("first", pairs[0])
        self.register_buffer("second", pairs[1])
        self.register_buffer("index", torch.tensor(all_patterns()[1]))
        # Adding the two halves makes the direction of reading irrelevant.
        self.encoder = nn.Sequential(nn.Linear(20, 128), nn.ReLU(), nn.Linear(128, 128), nn.ReLU())
        self.mapper = nn.Sequential(nn.Linear(128, 128), nn.ReLU(), nn.Linear(128, dim))
        self.local = nn.Linear(2 * dim, local)
        self.head = nn.Sequential(nn.Linear(local + 2 * dim, hidden), nn.ReLU(), nn.Linear(hidden, hidden), nn.ReLU(),
                                  nn.Linear(hidden, 1))
        # Cells start in the middle of the range that is not clipped, where they can learn.
        nn.init.constant_(self.mapper[2].bias, 0.3 / 4)
        nn.init.zeros_(self.head[4].weight)
        nn.init.zeros_(self.head[4].bias)

    def table(self):
        half = self.encoder(self.halves)
        # Kept within what the engine's 16-bit sums of four rows can hold.
        return TABLE_LIMIT * torch.tanh(self.mapper(half[self.first] + half[self.second]) / TABLE_LIMIT)

    def rows(self, cells):
        """The table row for each cell and direction."""
        n, r = self.size, REACH
        padded = F.pad(cells.view(-1, n, n), (r,) * 4, value=3).int()
        keys = []
        for dx, dy in ((1, 0), (0, 1), (1, 1), (-1, 1)):
            key = 0
            for slot in range(2 * r):
                k = -(slot + 1) if slot < r else slot - r + 1
                y, x = r + k * dy, r + k * dx
                key = key + (padded[:, y:y + n, x:x + n] << 2 * slot)
            keys.append(key.flatten(1))
        return self.index[torch.stack(keys, 2)]

    def cells(self, table, cells):
        return F.embedding(self.rows(cells), table).sum(2)

    def totals(self, table, cells, empty):
        """By region."""
        n = -(-self.size // REGION)
        cells = self.cells(table, cells).clamp(0, 1) * empty
        # Regions at the right and lower edge may be partly off the board.
        rest = n * REGION - self.size
        cells = F.pad(cells.view(-1, self.size, self.size, self.dim), (0, 0, 0, rest, 0, rest))
        return cells.view(-1, n, REGION, n, REGION, self.dim).sum((2, 4)).flatten(1, 2)

    def forward(self, cells, evals):
        cells = cells.int()
        empty = (cells == 0).unsqueeze(2).float()
        swapped = torch.where(cells == 0, cells, 3 - cells)
        table = self.table()
        both = torch.cat([self.totals(table, cells, empty), self.totals(table, swapped, empty)], 2)
        local = F.relu(self.local(both * REGION_GAIN)).sum(1) * LOCAL_GAIN
        return evals / EVAL_SCALE + self.head(torch.cat([local, both.sum(1) * TOTAL_SCALE * INPUT_GAIN], 1)).squeeze(1)


def targets(data, blend):
    """Probability of winning: a mix of what the search thought and how the game ended."""
    score = data["score"].astype(np.float32)
    p = 1 / (1 + np.exp(-score / EVAL_SCALE))
    known = data["result"] >= 0
    p = np.where(known, (1 - blend) * p + blend * data["result"], p)
    p = np.where(score >= MATE_BOUND, 1, np.where(score <= -MATE_BOUND, 0, p))
    return p.astype(np.float32)


def save(net, path):
    """Header, half lines in the order of their numbers, table as int16, head as float32; see Net::load."""
    with torch.no_grad():
        table = torch.round(net.table() * CELL_SCALE).short().cpu().numpy()
    with open(path, "wb") as f:
        sides = half_lines()
        f.write(struct.pack("<6I", MAGIC, net.dim, net.head[0].out_features, len(sides), net.local.out_features, REGION))
        f.write(np.array(sides, "u1").tobytes())
        f.write(table.astype("<i2").tobytes())
        # The constant factors of the inputs become part of the weights; the engine's cells count to 127.
        first = torch.full((net.head[0].in_features,), float(INPUT_GAIN))
        first[:net.local.out_features] = LOCAL_GAIN
        for layer, gain in ((net.local, REGION_GAIN / 127), (net.head[0], first.to(net.head[0].weight.device)),
                            (net.head[2], 1), (net.head[4], 1)):
            f.write((layer.weight * gain).detach().cpu().numpy().astype("<f4").tobytes())
            f.write(layer.bias.detach().cpu().numpy().astype("<f4").tobytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("prefix", nargs="+", help="PREFIX-train.bin and PREFIX-held.bin are read")
    parser.add_argument("output")
    parser.add_argument("--size", type=int, default=15)
    parser.add_argument("--dim", type=int, default=32)
    parser.add_argument("--hidden", type=int, default=32)
    parser.add_argument("--local", type=int, default=32, help="numbers per region")
    parser.add_argument("--batch", type=int, default=4096)
    parser.add_argument("--epochs", type=float, default=10)
    parser.add_argument("--rate", type=float, default=2e-3)
    parser.add_argument("--blend", type=float, default=0.3, help="weight of the game result in the target")
    parser.add_argument("--start", help="continue from this .pt file")
    parser.add_argument("--device", default="mps" if torch.backends.mps.is_available() else "cpu")
    args = parser.parse_args()
    torch.manual_seed(1)
    rng = np.random.default_rng(1)
    train, held = (np.concatenate([load(f"{p}-{kind}.bin", args.size) for p in args.prefix]) for kind in ("train", "held"))
    held = held[rng.permutation(len(held))[:100000]]
    goal, held_goal = targets(train, args.blend), targets(held, args.blend)
    net = Net(args.size, args.dim, args.hidden, args.local).to(args.device)
    if args.start:
        net.load_state_dict(torch.load(args.start, map_location=args.device))
    optimizer = torch.optim.AdamW(net.parameters(), lr=args.rate, weight_decay=1e-4)
    steps = int(args.epochs * len(train) / args.batch)
    print(f"{len(train)} positions, {steps} steps", flush=True)

    def batch(data, goals, rows):
        to = lambda x: torch.tensor(x).to(args.device)
        return to(data["cells"][rows]), to(data["eval"][rows].astype(np.float32)), to(goals[rows])

    def validate():
        """Cross-entropy above its minimum (the targets' own entropy): evaluation alone, network."""
        sums = np.zeros(3)
        with torch.no_grad():
            for i in range(0, len(held), 2048):
                cells, evals, goals = batch(held, held_goal, slice(i, i + 2048))
                for k, p in enumerate((evals / EVAL_SCALE, net(cells, evals))):
                    sums[k] += F.binary_cross_entropy_with_logits(p, goals, reduction="sum").item()
        q = held_goal.clip(1e-7, 1 - 1e-7)
        entropy = -(q * np.log(q) + (1 - q) * np.log(1 - q)).mean()
        return sums[0] / len(held) - entropy, sums[1] / len(held) - entropy

    start, order, at, running = time.time(), rng.permutation(len(train)), 0, []
    for step in range(1, steps + 1):
        warm = min(step / 200, 1)
        for group in optimizer.param_groups:
            group["lr"] = args.rate * warm * (0.02 + 0.98 * (1 + math.cos(math.pi * step / steps)) / 2)
        if at + args.batch > len(order):
            order, at = rng.permutation(len(train)), 0
        cells, evals, goals = batch(train, goal, order[at:at + args.batch])
        at += args.batch
        loss = F.binary_cross_entropy_with_logits(net(cells, evals), goals)
        optimizer.zero_grad()
        loss.backward()
        nn.utils.clip_grad_norm_(net.parameters(), 1.0)
        optimizer.step()
        if step % max(steps // 10, 1) == 0 or step == steps:
            before, now = validate()
            print(f"step {step} ({time.time() - start:.0f}s): held-out excess loss {now:.4f}, evaluation alone {before:.4f}",
                  flush=True)
            save(net, args.output)
            torch.save(net.state_dict(), args.output + ".pt")  # to continue from


if __name__ == "__main__":
    main()
