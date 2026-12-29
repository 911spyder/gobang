# Gobang

A five-in-a-row engine for [Gomocup](https://gomocup.org). Supports freestyle and standard rules on boards up to 20x20.

**New here? [How Gobang thinks](docs/README.md)** explains the engine with pictures, from the basic idea to the details.

**Want to play?** Download the Windows program from the [latest release](https://github.com/911spyder/gobang/releases/latest); [this page](docs/6-playing.md) explains how to use it.

## Building

    cmake -S . -B build && cmake --build build
    ctest --test-dir build --output-on-failure -j5

### Networks

The program picks the trained network for the board and rule from its own folder, where the build puts them, and plays without one if there is none. A file to use for every board, or `none`, can be given as argument:

    build/pbrain-gobang64 none

### Windows

Build the Windows program on macOS or Linux with mingw-w64. It needs the networks (`*.bin`) beside it, Windows 10 or later, and a processor with AVX2:

    cmake -S . -B build-windows -DCMAKE_TOOLCHAIN_FILE=cmake/windows.cmake && cmake --build build-windows

## Source and tools

Compare two builds (each opening is played twice, colours swapped):

    tools/match.py build/pbrain-gobang64 /path/to/old/pbrain-gobang64 -n 200 --turn 100 \
        --openings tools/openings-freestyle15.txt --sprt 0 20

| File | Purpose |
|---|---|
| `src/patterns` | Lookup tables: what a line becomes if a colour plays its centre |
| `src/board` | Position with incrementally updated patterns and evaluation |
| `src/search` | Alpha-beta search |
| `src/eval`, `src/weights_*.inc` | Static evaluation and its learned weights |
| `src/order_*.inc` | Learned values that decide in which order moves are tried |
| `src/net` | Neural network that corrects the evaluation |
| `nets/*.bin` | Trained networks by rule and board size. At 100 ms per move each makes the engine about 120 Elo stronger or more. Files of versions before 0.5 do not fit |
| `src/threats` | Solver for forced wins by fours (VCF) and by fours and open threes (VCT) |
| `src/protocol` | Gomocup text protocol and time management |
| `tools/match.py` | Match runner with Elo and SPRT; works with any Gomocup-protocol engine |
| `tools/make_openings.py` | Generates balanced openings for matches, using a strong engine as the judge |
| `tools/openings-*.txt` | 200 balanced openings each; `-b` is a second set, to confirm what the first one selected |
| `tools/tuner.cpp` | Generates self-play games and fits the evaluation weights |
| `tools/train_order.py` | Learns the order of the moves |

## Training

Retune the weights, using random openings and balanced ones, but never the match sets above (a lower held-out loss does not guarantee stronger play, so always confirm with a match):

    build/tuner generate standard 15 100 9 4000 1 >> data/s15.txt
    build/tuner generate standard 15 240 9 4000 2 balanced-openings.txt >> data/s15.txt
    build/tuner fit standard 9 src/weights_standard.inc data/s15.txt

Learn the order of the moves, from positions sampled inside the engine's own searches (needs PyTorch and numpy):

    build/tuner sample freestyle 15 120 9 1 nets/freestyle15.bin data/nn.txt > data/order-f15.txt
    build/tuner sample freestyle 20 100 9 1 - data/f20.txt > data/order-f20.txt
    tools/train_order.py src/order_freestyle.inc data/order-f15.txt data/order-f20.txt

Train a network (needs PyTorch and numpy; `--help` explains the design), and play with it:

    build/tuner generate freestyle 15 900 9 2500 1 balanced-openings.txt > data/nn.txt
    build/tuner export freestyle 15 data/nn data/nn.txt
    tools/train_net.py data/nn data/net.bin --epochs 4 --rate 3e-3 --blend 0.1
    build/pbrain-gobang64 data/net.bin

For another board or rule, start from an existing network (`--size 20 --start data/net.bin.pt`), which works better than starting from nothing. With a network file as last argument, `generate` plays with that network. Games of the first network, added to the older ones, made the second one 64 Elo stronger (95%: +30 to +99).

## License

[MIT](LICENSE)
