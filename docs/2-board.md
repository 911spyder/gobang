# 2. The board

[Threats](1-threats.md) · [Overview](README.md) · Next: [The search](3-search.md)

The search looks at hundreds of thousands of positions per second. In each it needs to know: can anyone complete five? Where are the threats? Who is better? Working that out from scratch each time would be far too slow.

The solution rests on two ideas:

1. **Look it up instead of working it out.** Every line that can occur is judged once, when the program starts.
2. **Update only what changes.** A new stone affects just the cells near it.

## One stone, forty cells

![What a stone changes, and how a line is stored](images/lines.svg)

A five through a cell can only involve the four cells to either side. The engine looks at five, because under the standard rule it has to be able to tell five from six. So a stone matters to no more than 5 cells in each of 8 directions: 40 cells.

Each of these cells holds four **line keys**, one per direction. A line key describes the ten neighbours with 2 bits each, 20 bits in total. That makes about a million possible keys, few enough for a table with an answer for each of them.

## What happens when a stone is placed

```mermaid
flowchart LR
    A["Place or remove<br/>a stone"] --> B["For each of the<br/>40 cells: change 2 bits<br/>of one line key"]
    B --> C["Look up the pattern<br/>of that line,<br/>for both colours"]
    C --> D{"Has the pattern<br/>changed?"}
    D -->|no| E["Done"]
    D -->|yes| F["Take the cell's old<br/>share out of all totals,<br/>put the new one in"]
```

Afterwards the board has these ready to read:

- **How many cells of each class** there are for either player. "Can white complete five?" is then just "is this counter above zero?"
- **A map of all cells with threats**, so that the solver doesn't have to look for them.
- **The sum of the learned numbers** from [chapter 4](4-evaluation.md), which is most of the static evaluation.
- **A fingerprint of the position**, by which the search recognises positions it has seen before.

Taking a move back works the same way, in reverse. The search does it all the time: play, look, take back.

<details>
<summary><b>Details for programmers</b></summary>

**The cells** are numbers in a 32×32 array with a border of 5 cells "off the board". A step in any direction is a plain addition, and looking 5 cells ahead never leaves the array.

**The tables** ([`src/patterns.cpp`](../src/patterns.cpp)):

| Table | From | To |
|---|---|---|
| `line` | 20-bit line key | Pattern for black and for white, 4 bits each |
| `cellClass` | 4 patterns, 16 bits | One of the seven classes |
| `cellValue` | 4 patterns | A rough value, to decide which moves to try first |
| `evalToMove`, `evalWaiting` | 4 patterns | The cell's learned share of the score, if this side is to move or not |

**The patterns** are defined by what they can become, not by drawings. A *five* is known. A *four* has one cell that makes a five, an *open four* has two. An *open three* has a cell that makes it an open four, and so on down. So the table builder needs no list of shapes, and handles gaps, edges and both rules the same way.

**Only 495 combinations.** For the learned numbers it doesn't matter which direction has which pattern. Nine patterns in four directions, regardless of order, make 495 combinations instead of 6,561.

**The fingerprint** (Zobrist hash) gives every cell and colour a random 64-bit number. The position's number is the XOR of those of its stones, so adding or removing one is a single operation, and the order of moves doesn't matter.

</details>

[Threats](1-threats.md) · [Overview](README.md) · Next: [The search](3-search.md)
