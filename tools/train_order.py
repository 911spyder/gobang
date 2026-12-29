#!/usr/bin/env python3
"""Learns in which order the search should try moves, from the output of `tuner sample`.

    tools/train_order.py OUTPUT.inc samples.txt...     needs PyTorch and numpy

The search is fastest if the first move it tries in a position is good enough to refute the
opponent's last move. So each sample is a position from inside a search, with all its moves tried
out. Every move gets a value, and the chance that it is tried first is taken to be proportional to
exp(value). Training maximises the chance that a refuting move is tried first.

The moves that good players choose in games are a poor substitute: most positions in a search are
ones that good players avoid. Such an order predicts games better, but plays worse.

    value = table[own patterns] + table[opponent's patterns] + history + killer

with separate numbers for positions in which the opponent threatens an open four.
"""
import argparse

import numpy as np
import torch

COMBOS = 495
WIDTH = 48
SCALE = 100  # ORDER_SCALE in src/eval.h
HISTORY_MAX = 16000  # as in src/search.cpp


def load(files):
    """(defending, moves), the latter with fields own, theirs, history, killer, refutes, present."""
    heads, rows = [], []
    for file in files:
        with open(file) as f:
            for line in f:
                words = line.split()
                # Where a best move is known already, the order hardly matters.
                if len(words) < 5 or words[2] != "0":
                    continue
                moves = [tuple(map(int, w.split(","))) for w in words[3:]]
                if not any(m[4] for m in moves):
                    continue
                row = np.zeros((WIDTH, 6), np.int16)
                row[:len(moves), :5] = moves
                row[:len(moves), 5] = 1
                heads.append(int(words[1]))
                rows.append(row)
    return np.array(heads), np.stack(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output")
    parser.add_argument("samples", nargs="+")
    parser.add_argument("--steps", type=int, default=4000)
    parser.add_argument("--device", default="mps" if torch.backends.mps.is_available() else "cpu")
    args = parser.parse_args()
    torch.manual_seed(1)
    defending, moves = load(args.samples)
    held = torch.arange(len(moves)) % 10 == 0
    defending = torch.tensor(defending).int().to(args.device)[:, None]
    own, theirs, history, killer, refutes, present = torch.tensor(moves).int().to(args.device).unbind(2)
    cells = [torch.zeros(2 * COMBOS, device=args.device, requires_grad=True) for _ in range(2)]
    extras = [torch.zeros(shape, device=args.device, requires_grad=True) for shape in (2, (2, 3))]
    optimizer = torch.optim.AdamW([dict(params=cells, weight_decay=0.03), dict(params=extras, weight_decay=0)], lr=0.03)

    def values(rows):
        k = defending[rows]
        v = cells[0][own[rows] + COMBOS * k] + cells[1][theirs[rows] + COMBOS * k]
        v = v + extras[0][k] * history[rows] / HISTORY_MAX + extras[1][k, killer[rows]]
        return v.masked_fill(present[rows] == 0, -1e9)

    train, test = (torch.nonzero(m)[:, 0].to(args.device) for m in (~held, held))
    for step in range(args.steps):
        if step == args.steps * 5 // 8:
            for group in optimizer.param_groups:
                group["lr"] *= 0.1
        rows = train[torch.randint(len(train), (2048,), device=args.device)]
        v = values(rows)
        loss = (torch.logsumexp(v, 1) - torch.logsumexp(v.masked_fill(refutes[rows] == 0, -1e9), 1)).mean()
        optimizer.zero_grad()
        loss.backward()
        optimizer.step()
    with torch.no_grad():
        first = refutes[test].gather(1, values(test).argmax(1, keepdim=True))[:, 0].float()
        before = refutes[test][:, 0].float()  # the samples list the moves in the engine's order
        for k, name in enumerate(("normal", "defending")):
            here = defending[test][:, 0] == k
            print(f"{name}: a refuting move comes first in {first[here].mean():.1%}, with the engine's order {before[here].mean():.1%}")

    unit = lambda x: str(int(np.clip(round(float(x) * SCALE), -30000, 30000)))
    tables = [c.detach().cpu().numpy().reshape(2, COMBOS) for c in cells]
    lines = lambda t: ",\n   ".join(", ".join(map(unit, t[i:i + 20])) for i in range(0, COMBOS, 20))
    history, killer = (e.detach().cpu().numpy() for e in extras)
    with open(args.output, "w") as f:
        f.write("{{" + ",\n  ".join("{{" + "},\n  {".join(lines(t[k]) for t in tables) + "}}" for k in (0, 1)) + "},\n")
        f.write(" {" + ", ".join(map(unit, history)) + "},\n")
        # Only differences between the moves of a position matter.
        f.write(" {" + ", ".join("{" + ", ".join(unit(k[i] - k[0]) for i in (1, 2)) + "}" for k in killer) + "}}\n")


if __name__ == "__main__":
    main()
