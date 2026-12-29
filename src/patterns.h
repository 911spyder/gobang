// Pattern tables: the engine's basic knowledge of lines.
//
// Everything the engine knows about a position comes from one question, asked for every empty
// cell, both colours and all four directions: "what would this line become if I played here?" The
// answer depends only on the 5 cells to either side, so all possible answers are computed once at
// startup and looked up afterwards.
//
//   line key (20 bits)  --line-->  Pattern (one per direction)
//   4 Patterns packed   --cellClass-->  CellClass  (tactics: is this a winning cell?)
//                       --evalToMove/evalWaiting-->  learned score contribution
//                       --order-->  learned chance of being a good move
//                       --cellValue-->  rough attractiveness, for the threat solver
#pragma once
#include <cstdint>
#include <vector>

// Freestyle: five or more in a row wins. Standard: exactly five wins; six or more ("overline")
// counts for nothing.
enum class Rule { Freestyle, Standard };

// What a line becomes, for one colour, if that colour plays the centre cell.
enum Pattern : uint8_t {
    P_NONE,
    P_ONE,
    P_TWO,         // one move from P_THREE
    P_OPEN_TWO,    // one move from P_OPEN_THREE
    P_THREE,       // one move from P_FOUR
    P_OPEN_THREE,  // one move from P_OPEN_FOUR
    P_FOUR,        // exactly one cell completes five
    P_OPEN_FOUR,   // two or more cells complete five
    P_FIVE,
};

// The four line patterns of a cell combined, ordered by strength.
enum CellClass : uint8_t {
    C_NONE,
    C_OPEN_THREE,
    C_DOUBLE_THREE,
    C_FOUR,
    C_FOUR_THREE,  // four plus open three
    C_OPEN_FOUR,   // open four or double four: wins unless the opponent has a five
    C_FIVE,
    C_COUNT,
};

// Number of different Pattern values.
constexpr int PATTERN_COUNT = P_FIVE + 1;
// Ways to combine four line patterns, regardless of direction.
constexpr int COMBO_COUNT = 495;

// A line key holds the 5 cells on either side of a centre cell, 2 bits each: 0 empty, 1 black, 2
// white, 3 off the board. The centre itself is not included.
// Four cells would be enough to see every five through the centre; the fifth is needed to tell
// five from six under the standard rule.
constexpr int LINE_REACH = 5;
constexpr int KEY_BITS = 4 * LINE_REACH;

// Position of a neighbour within the key. Offsets -5..-1 take slots 0..4 and offsets 1..5 take
// slots 5..9.
constexpr int keyShift(int offset) {
    return 2 * (offset < 0 ? offset + LINE_REACH : offset + LINE_REACH - 1);
}

struct PatternTables {
    // Low nibble: pattern for black; high nibble: pattern for white.
    std::vector<uint8_t> line;
    // Indexed by four packed 4-bit patterns.
    std::vector<uint8_t> cellClass;
    std::vector<int16_t> cellValue;  // for move ordering in the threat solver
    std::vector<int16_t> order[2][2];  // for the main search, see OrderWeights in eval.h
    std::vector<uint16_t> combo;     // 0..COMBO_COUNT-1
    // Contribution to the static score when this colour is to move, or waiting.
    std::vector<int16_t> evalToMove, evalWaiting;

    // The tables for a rule, built on first use and then shared by all boards.
    static const PatternTables& get(Rule rule);

private:
    explicit PatternTables(Rule rule);
};
