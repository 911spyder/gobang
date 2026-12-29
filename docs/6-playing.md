# 6. Playing against it

[Learning and testing](5-learning.md) · [Overview](README.md)

The engine has no window of its own. It is made to be run by another program, which shows the board, passes on the moves and keeps the time. Gomocup's own program for this is Piskvork, for Windows.

## Setting it up on Windows

1. Download the zip from the [latest release](https://github.com/911spyder/gobang/releases/latest).
2. Unpack everything into one folder. The three `.bin` files are the neural networks. Without them the engine still plays, but about 120 Elo weaker.
3. In Piskvork, choose `pbrain-gobang64.exe` as one of the players.

It needs Windows 10 or later and a processor with AVX2, which nearly every PC since 2013 has. Windows may warn about an unknown publisher, because the program is not signed.

On a Mac or Linux you can build it yourself, see the [project's front page](../README.md).

## Which games it knows

| | 15×15 | 20×20 | Other sizes from 5 to 20 |
|---|---|---|---|
| **Freestyle** | With network | With network | Without network |
| **Standard** | With network | Without network | Without network |

Renju, Caro and boards that aren't square are not supported.

## A conversation

The engine and the other program exchange lines of text. This is how a game begins:

```mermaid
sequenceDiagram
    participant P as Piskvork
    participant G as Gobang
    P->>G: START 15
    G->>P: OK
    P->>G: INFO timeout_turn 1000
    P->>G: INFO rule 0
    Note over G: Picks the network<br/>for this board
    P->>G: BEGIN
    G->>P: 7,7
    P->>G: TURN 8,8
    Note over G: Thinks
    G->>P: MESSAGE depth 12 score 1785 ...
    G->>P: 6,9
```

You can also type these lines yourself in a terminal. Columns and rows count from 0, so `7,7` is the centre of a 15×15 board.

## What it says while thinking

Before each move the engine writes a line to the log:

    MESSAGE depth 12 score 8496 nodes 60965 ms 102 net freestyle15

| Part | Meaning |
|---|---|
| `depth 12` | It looked 12 moves ahead, counting both players. Forced lines are followed further |
| `score 8496` | How good it thinks its position is: 0 is even, 1600 means a 73% chance of winning ([more](4-evaluation.md#what-the-number-means)). Above 29,000 it has found a win, below −29,000 a loss |
| `nodes 60965` | How many positions it looked at |
| `ms 102` | How long it took, in thousandths of a second |
| `net freestyle15` | The network it uses. `none` on a board that should have one means that the file is missing |

## How it uses its time

It stops a little before the limit: 4% of the time per move, but at least 0.03 seconds, are kept in reserve. If there is a limit for the whole game, it plans as if about 12 more moves were to come, and never spends more than a fifth of what is left on one. When a win is certain, it plays at once.

[Learning and testing](5-learning.md) · [Overview](README.md)
