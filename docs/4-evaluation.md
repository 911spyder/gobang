# 4. Judging a position

[The search](3-search.md) · [Overview](README.md) · Next: [Learning and testing](5-learning.md)

The search has to stop somewhere. Then it needs an answer to: *who is better here, and by how much?*

## What the number means

The score is a prediction of who will win.

| Score for the side to move | Odds of winning | Probability |
|---:|---:|---:|
| 0 | 1 : 1 | 50% |
| +1600 | 2.7 : 1 | 73% |
| +3200 | 7.4 : 1 | 88% |
| +4800 | 20 : 1 | 95% |
| −1600 | 1 : 2.7 | 27% |

Scores above 29,000 are not predictions. They mean the engine has found a win.

## Step one: add up the cells

Every empty cell is worth something to each player, depending on the four lines through it. A cell where white would get an open three is worth something to white, and more if it's white's turn. The engine has a learned number for each of the 495 combinations of patterns, separately for the side to move and the other side.

**The static evaluation is the sum of these numbers**, plus a few extras, such as for having any four to play at all. The board keeps the sums up to date, so reading the score costs next to nothing.

Its weakness: it adds up cells one by one. It can't see whether two strong cells are next to each other and work together, or lie at opposite ends of the board.

## Step two: the neural network

A small neural network fills that gap. It doesn't replace the first score, it **corrects** it.

![The network, step by step](images/network.svg)

In words:

1. **Each cell** gets 32 numbers instead of one. What they stand for wasn't decided by us, it came out of the training.
2. **Each region** of 3×3 cells adds up the numbers of its cells. That shows whether strong cells are close together.
3. **A small layer** judges each region. It is the same for all of them (25 on this board, 49 on 20×20), so what it learns in one corner works everywhere.
4. **The head** combines the regions with the totals of the whole board into one number, the correction.

There are three networks: for freestyle on 15×15 and 20×20, and for standard on 15×15. The engine picks the right one from its own folder. On any other board it uses step one alone, because a network only knows boards like those it was trained on: the one for 15×15 made the engine about 100 Elo *weaker* on 20×20.

## Why it is fast enough

A network that is twice as accurate is no use if the search gets only half as deep. Three things keep it cheap:

- **A table instead of a calculation.** The first and largest part of the network depends only on single lines. Its result is stored for every possible line, 66,430 rows of 32 numbers.
- **Only what has changed.** A stone changes at most 40 cells, and only the regions containing them are judged again.
- **Only when it matters.** If the simple score is already far outside the range the search is interested in, the correction would hardly change the answer, and is skipped.

<details>
<summary><b>Details for programmers</b></summary>

**Scale.** The static evaluation is a logistic regression, so its score is a logarithm of odds. `EVAL_SCALE` = 1600 units are 1.0 in the logarithm.

**Sizes** ([`src/net.h`](../src/net.h)):

| Part | Shape | Parameters |
|---|---|---:|
| Table | 66,430 rows × 32, 16-bit integers | 2,125,760 |
| Region layer | 64 → 32, shared by all regions | 2,080 |
| Head | 96 → 32 → 32 → 1 | 4,193 |

**Rows.** A line consists of two halves of 5 cells. Each half has 364 possible fillings, counting those that end at the edge. A line read backwards is the same line, so there is one row for each unordered pair of halves: 364 · 365 / 2 = 66,430. The table takes 4.3 MB.

**In training the rows are not free.** A small extra network computes them from the pattern, so that rare patterns get sensible values too. The engine only gets the finished table.

**Clipping.** Each cell's sum is cut off below 0 and above 1. Without that, everything would again be a plain sum over lines. With it, the value of a line depends on the other lines through the same cell.

**Integers and floats.** Table, cells and region sums are 16-bit integers, so that adding and then removing a stone gives exactly the old values, however often. The later layers use floating point.

**Keeping up with the search.** `NetState` compares the moves of the position with those of the last one it evaluated, and undoes or adds only the difference. Regions affected are marked as out of date and judged again when needed.

**Skipping.** If the static score is more than `NET_MARGIN` = 3000 units outside the search window, it is used without the correction.

</details>

[The search](3-search.md) · [Overview](README.md) · Next: [Learning and testing](5-learning.md)
