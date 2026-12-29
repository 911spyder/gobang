# 1. Threats

[Overview](README.md) · Next: [The board](2-board.md)

Five in a row is a game of threats. Most games are not won by slowly building up an advantage, but by a series of moves the opponent *has* to answer, until one of them can't be answered.

## The shapes

![What a line becomes when black plays the marked cell](images/shapes.svg)

The engine asks this question for every empty cell, every direction and both players. Note that it is not about what *is* on the board, but about what a move there *would create*.

It also counts shapes that people easily overlook. In the fifth picture no four stones stand side by side, but there are two gaps, and filling either one makes five. So it is as good as an open four. Under the standard rule that doesn't work: filling a gap would make six.

## Two threats at once

One threat can usually be answered. Two at once often can't.

![Three ways to make two threats with one move](images/double-threats.svg)

This gives each empty cell a **class**, from harmless to winning:

| Class | What playing there achieves |
|---|---|
| Five | Wins at once |
| Open four | Wins with the next move, unless the opponent completes five first. Includes the double four |
| Four and three | Forces a block, with an open three to follow up |
| Four | Forces a block |
| Double three | Two open threes |
| Open three | Threatens an open four |
| None | No immediate threat |

## Defending

If the opponent has an open three, only a few moves help: those that take away *every* open four being threatened. There is one other option, counter-attack: making a four of our own forces them to answer first.

![The moves that stop an open three](images/defences.svg)

If we ignore the three and play elsewhere, the opponent makes an open four and wins. This can be checked exactly, without trying the moves out. Before v0.6 the engine tried a dozen replies here, most of them hopeless, and spent a large part of its search on that. Leaving them out was the first step towards the more selective search of v0.6.

## Wins that can be forced

A player who only makes threats leaves the opponent hardly any choice. Such lines can be followed very deep, because they barely branch. That is the job of the **threat solver** ([`src/threats.cpp`](../src/threats.cpp)). It looks for two kinds of win.

### Fours only (VCF)

*Victory by continuous fours.* Every attacking move makes a four, and there is exactly one reply.

![A win by fours alone](images/fours.svg)

With one possible reply each time, the solver only has to choose between the attacker's own fours. This is so cheap that the engine even does it at the end of the lines it searches.

### Fours and open threes (VCT)

*Victory by continuous threats.* Open threes allow the defender several replies, and the win only counts if it works against **all** of them.

![A win by fours and threes](images/threats.svg)

```mermaid
flowchart TD
    A["Attacker to move"] -->|"one winning move is enough"| B["Play a four or an open three"]
    B --> C["Defender to move"]
    C -->|"every defence has to fail"| D["Try each move that<br/>stops the threat"]
    D --> A
    A -->|"can complete five<br/>or make an open four"| W["Win proven"]
    C -->|"no threat left, or the<br/>defender wins first"| X["This attack fails"]
```

The engine uses this search twice per decision: to look for our own win, and to check that our intended move doesn't hand the opponent one.

<details>
<summary><b>Details for programmers</b></summary>

- **"Found" is a proof, "not found" is not.** The solver only considers threats, and it has a limited budget. It can miss a win, but it never invents one. The tests check this by playing out the claimed wins against every reply.
- **Defences are complete.** A defence counts if it takes away all open fours being threatened, or if it makes a four. `Board::forEachDefence()` finds them by looking up what the threatened cell *would* see. The tests compare it with trying every cell in more than 20,000 positions.
- **Step by step.** VCT tries short attacks first, then longer ones, up to 24 attacking moves. VCF is a plain depth-first search of up to 40 fours, as each has just one reply.
- **Remembering failures.** Positions without a VCF are stored, so that they aren't searched again. A failure is stored only if no line below it was cut short by the budget. Otherwise "ran out of time" would turn into "there is no win" (`truncated_`).
- **Budget.** At the root each VCT search gets 1/16 of the thinking time. Each VCF search at the end of a line gets 200 positions.

</details>

[Overview](README.md) · Next: [The board](2-board.md)
