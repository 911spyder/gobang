# 3. The search

[The board](2-board.md) · [Overview](README.md) · Next: [Judging a position](4-evaluation.md)

The search answers one question: *if both sides play as well as possible, which move leads to the best position?*

## Taking turns

We pick the move that is best for us. The opponent then picks the reply that is worst for us. Then it's our turn again. If you follow every line to a certain depth and judge the final positions, you can work out from the bottom up what each move is worth.

The catch is how fast the number of lines grows. Everything below is about not having to look at most of them.

## Alpha-beta: what doesn't need checking

![Alpha-beta search on a small tree](images/alpha-beta.svg)

Once we know that move A is worth 3, move B is finished as soon as *one* reply holds it to 2. How much worse B might get doesn't matter. **This loses nothing**: the result is the same as if every position had been looked at.

It works best if good moves are tried first. The sooner a strong move is found, the sooner the others are refuted. So the order in which moves are tried matters a lot.

### Which moves come first

The best move from an earlier, shallower search of the same position always goes first. The others are ranked by a **learned value**. It depends on what the move would do for us, what the opponent could do there, and how well a move on that cell has worked in similar positions.

The engine learned this from its own searches. Tens of thousands of positions were picked out from the middle of a search, and every plausible move was tried to see which ones refute the opponent's last move. In positions the training had not seen, the learned order puts a refuting move first in about 77% of cases, where hand-made rules managed 70%. When defending against an open four it's 93% instead of 88%.

A lesson learned on the way: our first attempt used the moves chosen in real games. It predicted good moves better, and played *worse*. Most positions inside a search come from bad moves, and what counts there is the quickest way to punish them.

## Taking risks

Alpha-beta alone isn't enough. A strong engine also skips things that *probably* don't matter. That loses a little accuracy, but gains depth. Whether it pays off can only be found out in matches.

| Shortcut | The idea |
|---|---|
| **Only nearby cells** | A move far from all stones is hardly ever good |
| **Only the best 16 moves** | Ranked as above. For our own next move it's 60 |
| **Skipping unlikely moves** | A move whose learned value is far below the best one's is left out |
| **Late moves less deeply** | A move that is tried late and makes no threat is first searched less deeply. If it surprises us, it is searched again properly |
| **Skipping late moves** | Close to the end of a line, late moves without a threat are left out altogether |
| **Far ahead** | If we are so far ahead that the opponent won't catch up in the remaining moves, stop |
| **Far behind** | The same the other way round, as long as we can't make a four |
| **No delaying fours** | At the end of a line, a four that doesn't stop the opponent's threat is skipped, as it only puts off the inevitable |

At the end of a line, the position is not always judged at once. If an open four is being threatened, the defences are searched first, and if we have fours to play, the solver looks for a win. Judging a position in the middle of an exchange would be misleading.

## The path through one position

```mermaid
flowchart TD
    A["New position"] --> B{"Can someone complete five,<br/>or can we make an open four?"}
    B -->|yes| B1["Win, loss, or<br/>a forced block"]
    B -->|no| C{"End of the line?"}
    C -->|"yes, and quiet"| C1["Evaluate,<br/>or win by fours"]
    C -->|"no, or an open four<br/>is being threatened"| D{"Seen before, and<br/>searched deeply enough?"}
    D -->|yes| D1["Reuse the result"]
    D -->|no| E{"Far ahead<br/>or far behind?"}
    E -->|yes| E1["Stop here"]
    E -->|no| F["Rank the moves"]
    F --> G["Try the next move:<br/>same path, one move deeper"]
    G --> H{"Already good enough that the<br/>opponent would avoid this?"}
    H -->|yes| I["Remember the result"]
    H -->|"no, and moves are left"| G
    H -->|"no, and none are left"| I
```

## Remembering positions

Different orders of moves often lead to the same position. A large table, the *transposition table*, keeps what is known about each: the score, how deep it was searched, and the best move. It also links one round of deepening to the next.

## Being sure about a win

Because the search looks at only 16 moves per position, a position can *look* lost when the saving move just wasn't among them. For comparing moves that's good enough. For the claim "I've won, I can stop thinking" it isn't.

So when a round of the search ends with a win or loss, it is repeated in **careful mode**. Then every candidate has to fail before a position counts as lost, and older results without that care are ignored. Only if the claim survives does the engine rely on it. (Version 0.5 once announced a win after a thousandth of a second in a position that was actually lost.)

<details>
<summary><b>Details for programmers</b></summary>

All of this is in [`src/search.cpp`](../src/search.cpp). It is an iterative deepening principal variation search in negamax form. Scores are from the point of view of the side to move; 1600 units are a factor of *e* in the odds of winning ([chapter 4](4-evaluation.md)).

**The settings.** *d* is the remaining depth, *i* the number of moves tried before this one, and "narrow" a node searched with an empty window. "Quiet" means that a move makes no open three or better, and prevents nothing stronger than one.

| Shortcut | Applies to | Rule |
|---|---|---|
| Moves per node | all | 16; 60 at the root |
| Far ahead | narrow, d ≤ 6 | static score ≥ beta + 800·d |
| Far behind | narrow, d ≤ 5, no four to play | static score ≤ alpha − 1000·d |
| Skip unlikely moves | narrow, d ≤ 8, not defending, no four | value more than 5.0 below the best |
| Skip late moves | narrow, d ≤ 8, quiet | i ≥ 6 + d²/2 |
| Reduce quiet moves | d ≥ 2, i ≥ 2 | by ln(d)·ln(i+1)/2 plies, rounded; 1 more in narrow nodes |
| Reduce late threats | d ≥ 3, i ≥ 4 | by 1 ply |
| Reduce late defences | d ≥ 3, i ≥ 3 | by 1 ply |

**Threats extend the search.** Blocking a five costs no depth, as there is no choice. A position with an open four threatened is never evaluated directly.

**The table** has 16-byte entries: key, score, move, depth, kind of bound, and whether a win or loss was proven in careful mode. New results always replace old ones. Distances to a win are stored relative to the position, not to the root.

**Move ordering.** The value is the sum of a number for our combination of patterns in the cell, one for the opponent's, a share of the history score of cell and colour, and a bonus for the two "killer" moves of the ply. There are separate numbers for defending against an open four, and for each rule. A difference of 1.0 means *e* times the chance of refuting. `tuner sample` collects the positions, [`tools/train_order.py`](../tools/train_order.py) does the training.

**Finding out where time goes.** Counting positions by kind before v0.6 showed that about 85% of the moves tried were replies to a threatened open four. Quiet moves, the ones most shortcuts dealt with, were less than 2%. That is why reducing quiet moves harder hardly helped, while exact defences did.

**The clock.** From the time per move we keep back 4%, but at least 30 ms, for communication. With a limit for the whole game, we plan for about 12 more moves and allow at most a fifth of the remaining time for one. A new round starts only if less than half the time is used. The clock is read every 256 positions.

**Memory.** Move lists live on the heap. As local variables they took about 5 KB per level, which overflowed the stack in long forced lines.

</details>

[The board](2-board.md) · [Overview](README.md) · Next: [Judging a position](4-evaluation.md)
