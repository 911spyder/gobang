# 5. Learning and testing

[Judging a position](4-evaluation.md) · [Overview](README.md)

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

Each at 0.1 seconds per move, on freestyle 15×15 and opening set B:

| Version | Main change | Elo gained | 95% range |
|---|---|---:|---|
| v0.4 | Network trained on more and better games | +64 | +30 to +99 |
| v0.5 | Network looks at 25 regions | +43 | +11 to +76 |
| v0.6 | More selective search | +96 | +66 to +128 |

The search of v0.6 also gained on the board types without a network: +103 (+70 to +137) with the standard rule and +131 (+97 to +168) on 20×20.

## What is still missing

Against Rapfi the engine loses more than 90% of its games. The reason we found: with a similar number of positions, Rapfi looks much further ahead.

| At 0.1 seconds, in 28 difficult positions | Before v0.6 | v0.6 | Rapfi |
|---|---:|---:|---:|
| Typical depth | 7 | 8 | 13 |
| Played a losing move | 22 | 16 | 4 |

These positions come from games that v0.5 lost, and Rapfi was also the judge, so the comparison flatters it. The two engines may also count depth differently. But the direction is clear: the search has to waste even less. Learning the order of the moves was one step in that direction.

Also still open: the engine has not played at real tournament time limits. The Windows program is built and tested automatically with every push.

<details>
<summary><b>Details for programmers</b></summary>

**The cell weights** are fitted by [`tools/tuner.cpp`](../tools/tuner.cpp): logistic regression on the results of the games, using only quiet positions. The weight of a combination is the sum of its four patterns' weights plus a correction that is held close to zero, so that rare combinations stay sensible.

**The network** is trained by [`tools/train_net.py`](../tools/train_net.py) (PyTorch). The target is 90% the search's score and 10% the result of the game, both as probabilities. Positions before a random move don't use the result, as it says nothing about them. Training and test games are split by opening, since games with the same opening share positions.

**Measuring training.** The loss is the cross-entropy minus the part that no prediction could avoid. On unseen games the static evaluation has 0.0699 and the current network 0.0431. A lower loss suggests stronger play, but doesn't guarantee it. Matches decide.

**Matches** are run by [`tools/match.py`](../tools/match.py) with any engine that speaks the Gomocup protocol. The range comes from the results of *pairs* of games, as the two games of an opening are related.

**Tests.** `ctest` compares the pattern tables with a simple independent referee, the defence finder with trying every move, the solver's wins with all possible replies, and the network's running sums with a fresh calculation.

**Rapfi** is under the GPL. It serves as a sparring partner and to pick balanced openings. None of its code is used, and none of its scores are used for training.

</details>

[Judging a position](4-evaluation.md) · [Overview](README.md)
