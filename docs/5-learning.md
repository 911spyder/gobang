# 5. Learning and testing

[Judging a position](4-evaluation.md) · [Overview](README.md) · Next: [Playing against it](6-playing.md)

Nobody told the engine how much an open three improves the chances of winning. It found out by playing against itself, hundreds of thousands of times.

## The learning loop

```mermaid
flowchart LR
    A["Balanced<br/>openings"] --> B["The engine plays<br/>against itself"]
    B --> C["Positions, with the<br/>search's opinion and<br/>the result of the game"]
    C --> D["Training: predict<br/>who will win"]
    D --> E["New candidate"]
    E --> F{"Does it win the<br/>matches?"}
    F -->|yes| G["New version"] --> B
    F -->|no| H["Drop it"]
```

**The trick:** a search that looks several moves ahead judges a position better than the evaluation alone. If the evaluation learns to predict what the search will find, it gets better. The search built on it then gets better too, and produces better games to learn from.

A few choices matter a lot here:

- **Balanced openings.** If one side is winning from the start, there is little to learn. A strong engine picks out openings that are about even.
- **Occasional random moves.** During a search the evaluation mostly sees positions that good players would avoid. About one move in twenty is random, so that such positions occur in the games.
- **Testing on unseen games.** Some of the openings are never used for training, to notice if the network merely memorises.

The network for freestyle 15×15 has learned from about 700,000 games. Those for standard and 20×20 started from it and learned from another 200,000 and 550,000 games on their own boards. That worked better than starting from nothing.

## How we know that a change helps

Many plausible ideas make an engine weaker, and you can't tell by looking. So every change that could affect its play is tested in matches.

```mermaid
flowchart TD
    A["Idea"] --> B["400 games against the old<br/>version, on opening set A"]
    B --> C{"Better?"}
    C -->|no| X["Drop it"]
    C -->|yes| D["400 games on opening set B"]
    D --> E{"Still better?"}
    E -->|no| X
    E -->|yes| F["Also check longer thinking time,<br/>the other rule and the larger board"]
    F --> G["Release"]
```

- **Every opening is played twice**, with sides swapped, so that nobody profits from a good starting position.
- **Always with an uncertainty.** After 400 games a result like "+40 Elo" really means "probably between +10 and +70".
- **Two sets of openings.** Whoever tries twenty variants and picks the best one has also picked the luckiest. The second set shows what's really there.

The caution is justified. In one round of tests for v0.6, one shortcut made the search a whole move deeper, and cost 152 Elo: it trusted the score in positions where the opponent was threatening an open four.

## Results so far

What each version gained over the one before, in Elo, at 0.1 seconds per move. The range in brackets contains the true value with 95% probability.

| Version | Main change | Freestyle 15×15 | Freestyle 20×20 | Standard 15×15 |
|---|---|---|---|---|
| v0.4 | Network trained on more and better games | **+64** (+30 to +99) | – | – |
| v0.5 | Network looks at 25 regions | **+43** (+11 to +76) | – | – |
| v0.6 | More selective search | **+96** (+66 to +128) | **+131** (+97 to +168) | **+103** (+70 to +137) |
| v0.7 | Learned order of moves | **+39** (+10 to +69) | **+44** (+12 to +76) | +16 (−15 to +47) |
| v0.8 | Networks for 20×20 and standard | – | **+123** (+88 to +161) | **+146** (+112 to +183) |

A dash means that the version changed nothing there. Each number comes from 400 games. Where there are two sets of openings, it is from the second one, which played no part in choosing the change. The gain of v0.7 in standard is too small to be certain.

**Do the networks also help with more time?** Yes. At 3 seconds per move, thirty times as long, the engine with its network played 200 games on each board against itself without one:

| | Won | Lost | Drawn | Elo gained | 95% range |
|---|---:|---:|---:|---:|---|
| Freestyle 15×15 | 123 | 65 | 12 | +104 | +58 to +153 |
| Freestyle 20×20 | 127 | 73 | 0 | +96 | +47 to +150 |
| Standard 15×15 | 121 | 56 | 23 | +117 | +72 to +166 |

## What is still missing

Against Rapfi the engine loses about nine games out of ten. In 100 games on each board:

| | Won | Lost | Drawn |
|---|---:|---:|---:|
| Freestyle 15×15 (v0.7) | 7 | 93 | 0 |
| Freestyle 20×20 (v0.8) | 10 | 90 | 0 |
| Standard 15×15 (v0.8) | 11 | 87 | 2 |

The main reason we found: with a similar number of positions, Rapfi looks much further ahead.

| At 0.1 seconds, in 28 difficult positions | Before v0.6 | v0.6 | v0.7 | Rapfi |
|---|---:|---:|---:|---:|
| Typical depth | 7 | 8 | 8 | 13 |
| Played a losing move | 22 | 16 | 18 | 4 |

These positions come from games that v0.5 lost, and Rapfi was also the judge, so the comparison flatters it. The two engines may also count depth differently. But the direction is clear: the search has to waste even less. The learned order of moves in v0.7 won games, but didn't help in these positions.

**More time does not close the gap.** At 3 seconds per move, v0.8 won 6 of 100 games on freestyle 15×15, lost 91 and drew 3.

## Settings for longer games

The settings of the search were first chosen at 0.1 seconds per move. At 3 seconds, a more careful search is better: it looks at 24 moves per position instead of 16, and skips fewer of those that the learned order rates poorly. We tried seven changes in 200 games each, and then this combination against v0.8 in 400 games per row, on the second set of openings:

| | Time per move | Elo gained | 95% range |
|---|---|---:|---|
| Freestyle 15×15 | 3 s | +41 | +12 to +71 |
| Freestyle 20×20 | 3 s | +40 | +9 to +72 |
| Standard 15×15 | 3 s | +87 | +59 to +116 |
| Freestyle 15×15 | 0.1 s | 0 | −29 to +29 |

Tournament games may allow even more time, which we have not tested.

<details>
<summary><b>Details for programmers</b></summary>

**The cell weights** are fitted by [`tools/tuner.cpp`](../tools/tuner.cpp): logistic regression on the results of the games, using only quiet positions. The weight of a combination is the sum of its four patterns' weights plus a correction that is held close to zero, so that rare combinations stay sensible.

**The network** is trained by [`tools/train_net.py`](../tools/train_net.py) (PyTorch). The target is 90% the search's score and 10% the result of the game, both as probabilities. Positions before a random move don't use the result, as it says nothing about them. Training and test games are split by opening, since games with the same opening share positions.

**Measuring training.** The loss is the cross-entropy minus the part that no prediction could avoid. On unseen games, the static evaluation and the network score:

| | Static evaluation | With network |
|---|---:|---:|
| Freestyle 15×15 | 0.0699 | 0.0431 |
| Freestyle 20×20 | 0.0772 | 0.0519 |
| Standard 15×15 | 0.0784 | 0.0529 |

 A lower loss suggests stronger play, but doesn't guarantee it. Matches decide.

**Matches** are run by [`tools/match.py`](../tools/match.py) with any engine that speaks the Gomocup protocol. The range comes from the results of *pairs* of games, as the two games of an opening are related.

**A new kind of board** starts from an existing network (`--start`). From nothing, the loss was 0.0569 instead of 0.0519 on 20×20, and 0.0564 instead of 0.0529 in standard. Before that, the unchanged freestyle 15×15 network was already worth +94 Elo in standard, but cost 106 on 20×20.

**Tests.** `ctest` compares the pattern tables with a simple independent referee, the defence finder with trying every move, the solver's wins with all possible replies, the network's running sums with a fresh calculation, and checks that each board gets its network. With every push, GitHub builds the Windows program and tests that very file on Windows.

**Rapfi** is under the GPL. It serves as a sparring partner and to pick balanced openings. None of its code is used, and none of its scores are used for training.

</details>

[Judging a position](4-evaluation.md) · [Overview](README.md) · Next: [Playing against it](6-playing.md)
