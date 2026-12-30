# How Gobang thinks

This is a guided tour of the engine for people who like to know how things work. The first chapter needs no programming knowledge. Later ones go deeper, down to the details that decide how strong the engine is.

| Chapter | What it explains | For whom |
|---|---|---|
| **This page** | The whole engine in five minutes | Everyone |
| [1. Threats](1-threats.md) | The game, its shapes, and wins that can be forced | Everyone |
| [2. The board](2-board.md) | How the engine sees lines, and why that is fast | Curious readers, programmers |
| [3. The search](3-search.md) | How it looks ahead, and what it dares to skip | Curious readers, programmers |
| [4. Judging a position](4-evaluation.md) | The learned score and the neural network | Curious readers, programmers |
| [5. Learning and testing](5-learning.md) | Where the knowledge comes from, and how we know a change helps | Everyone |
| [6. Playing against it](6-playing.md) | Download, setup, and what the engine tells you while it thinks | Everyone |

Unfamiliar word? See the [glossary](#glossary).

## The game

Two players take turns placing a stone on a 15×15 or 20×20 board. Whoever first gets **five in a row**, in any direction, wins. Under the *freestyle* rule six or more also count. Under the *standard* rule only exactly five do.

The rules take a minute to learn, but there are far too many possible games to try them all. An engine therefore has to do two things well: **look ahead** cleverly, and **judge** the positions where it has to stop looking.

## The four parts

```mermaid
flowchart LR
    M["Tournament manager"] <-->|"moves, clock"| P["Protocol<br/>speaks Gomocup"]
    P --> S["Search<br/>looks ahead"]
    S --> T["Threat solver<br/>finds forced wins"]
    S --> E["Evaluation<br/>judges a position"]
    N["Neural network<br/>corrects the judgement"] --> E
    S --> B["Board<br/>knows every line"]
    T --> B
    E --> B
```

- **Board.** Knows at any moment what every empty cell would mean to either player, for example "white would get an open four here".
- **Threat solver.** Looks only at moves that force the opponent to answer. That lets it see some wins more than ten moves ahead.
- **Search.** Looks at everything else: my move, your reply, my reply to that, and so on.
- **Evaluation.** Turns a position into a number: how likely is the side to move to win? It was learned from games the engine played against itself. A small neural network makes it more accurate, one for each kind of board used in the tournament.

## From the opponent's move to ours

```mermaid
flowchart TD
    A["The opponent has moved"] --> B{"Can someone complete<br/>five, or can we make<br/>an open four?"}
    B -->|yes| C["Play the obvious move"]
    B -->|no| D{"Does the threat solver<br/>find a forced win?"}
    D -->|yes| E["Play it"]
    D -->|no| F["Search one move deeper<br/>than before"]
    F --> G{"Does our favourite allow<br/>the opponent a forced win?"}
    G -->|yes| H["Rule it out"] --> F
    G -->|no| I{"Enough time for<br/>another round?"}
    I -->|yes| F
    I -->|no| J["Play the favourite"]
```

The search doesn't start by looking ten moves ahead. It looks one move ahead, then two, then three, until time runs out. That sounds wasteful, but it isn't: each round tells the next one which moves to try first, and that saves far more than it costs. It also means there is always a move ready to play.

Here is a real example, with six stones on the board. "Moves ahead" counts the moves of both players.

| Moves ahead | Positions looked at | Time | Favourite |
|---:|---:|---:|---|
| 1 | 63 | under 1 ms | 9,7 |
| 3 | 363 | under 1 ms | 10,7 |
| 6 | 1,349 | 3 ms | 10,7 |
| 9 | 6,628 | 13 ms | 10,7 |
| 12 | 85,922 | 93 ms | 10,7 |

If the engine tried just 24 moves in each position, looking 12 moves ahead would mean about 37,000 trillion lines of play. It gets by with 86,000 positions. How that is possible is the subject of [chapter 3](3-search.md).

## Where the engine stands

Every version so far has been stronger than the one before, but the engine is still far from the top. Against [Rapfi](https://github.com/dhbloo/rapfi), one of the strongest engines there are, it wins about one game in ten at 0.1 seconds per move. [Chapter 5](5-learning.md) shows how we measure this, and what we think is missing.

## Glossary

| Word | Meaning |
|---|---|
| **Four** | A line that needs just one more stone for five |
| **Open four** | Two different cells complete five. The opponent can block only one, so it wins, unless they complete five first |
| **Open three** | A line that becomes an open four with one more stone |
| **Forced win** | A win against every possible reply |
| **VCF, VCT** | Forced wins by fours only, and by fours and open threes |
| **Ply** | One move by one player |
| **Depth** | How many plies the search looks ahead |
| **Position** or **node** | One arrangement of stones that the search looks at |
| **Pruning** | Leaving out moves or positions that are unlikely to matter |
| **Evaluation** | The number that says how good a position looks without further search |
| **Elo** | A scale for playing strength. 100 Elo more means scoring about 64% |

## Changing the pictures

The pictures are drawn by [`diagrams.py`](diagrams.py), which needs only Python: `python3 docs/diagrams.py`. The flow charts are [Mermaid](https://mermaid.js.org) text inside these pages.
