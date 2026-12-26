#pragma once
#include <cstdint>
#include <vector>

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

// A line key holds the 5 cells on either side of a centre cell, 2 bits each:
// 0 empty, 1 black, 2 white, 3 off the board. The centre itself is not included.
constexpr int PATTERN_COUNT = P_FIVE + 1;
// Ways to combine four line patterns, regardless of direction.
constexpr int COMBO_COUNT = 495;

constexpr int LINE_REACH = 5;
constexpr int KEY_BITS = 4 * LINE_REACH;

constexpr int keyShift(int offset) {
    return 2 * (offset < 0 ? offset + LINE_REACH : offset + LINE_REACH - 1);
}

struct PatternTables {
    // Low nibble: pattern for black; high nibble: pattern for white.
    std::vector<uint8_t> line;
    // Indexed by four packed 4-bit patterns.
    std::vector<uint8_t> cellClass;
    std::vector<int16_t> cellValue;  // for move ordering
    std::vector<uint16_t> combo;     // 0..COMBO_COUNT-1
    // Contribution to the static score when this colour is to move, or waiting.
    std::vector<int16_t> evalToMove, evalWaiting;

    static const PatternTables& get(Rule rule);

private:
    explicit PatternTables(Rule rule);
};
