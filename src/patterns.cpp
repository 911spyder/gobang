#include "patterns.h"

#include "eval.h"

#include <algorithm>
#include <array>

namespace {

// Length of a complete line, including the centre, and the index of the centre in it.
constexpr int CELLS = 2 * LINE_REACH + 1;
constexpr int CENTRE = LINE_REACH;
// Marks lines not classified yet.
constexpr uint8_t UNKNOWN = 0xff;

// Lines are numbered in base 3, one digit per cell, so adding POW3[i] puts an own stone on empty
// cell i.
constexpr std::array<int, CELLS + 1> POW3 = [] {
    std::array<int, CELLS + 1> p{};
    p[0] = 1;
    for (int i = 1; i <= CELLS; ++i) p[i] = p[i - 1] * 3;
    return p;
}();

// Classifies 11-cell lines seen from one colour: 0 empty, 1 own, 2 blocked.
// The definitions are recursive: an open three is whatever can become an open four in one move,
// and so on down. This covers broken shapes such as X.XX without listing them, and gets edges,
// blocked ends and overlines right by itself. Every step adds a stone, so the recursion ends, and
// the memo makes sure each of the 3^11 lines is computed only once.
class LineClassifier {
public:
    explicit LineClassifier(Rule rule) : exact_(rule == Rule::Standard), memo_(POW3[CELLS], UNKNOWN) {}

    // The centre must be an own stone.
    uint8_t classify(int code) {
        if (memo_[code] != UNKNOWN) return memo_[code];
        return memo_[code] = compute(code);
    }

private:
    static int cell(int code, int i) { return code / POW3[i] % 3; }

    // Does the unbroken run of own stones through the centre win?
    bool isFive(int code) const {
        int lo = CENTRE, hi = CENTRE;
        while (lo > 0 && cell(code, lo - 1) == 1) --lo;
        while (hi < CELLS - 1 && cell(code, hi + 1) == 1) ++hi;
        int run = hi - lo + 1;
        return exact_ ? run == 5 : run >= 5;
    }

    // Tries an own stone on every empty cell and derives the class from the best result.
    uint8_t compute(int code) {
        if (isFive(code)) return P_FIVE;
        int fives = 0;
        uint8_t best = P_NONE;
        for (int i = 0; i < CELLS; ++i) {
            if (cell(code, i) != 0) continue;
            uint8_t next = classify(code + POW3[i]);
            if (next == P_FIVE) ++fives;
            best = std::max(best, next);
        }
        // Two different completing cells cannot both be blocked. That includes shapes such as
        // X.XXX.X, which is why "open four" means more here than four in a row with two open ends.
        if (fives) return fives >= 2 ? P_OPEN_FOUR : P_FOUR;
        switch (best) {
            case P_OPEN_FOUR: return P_OPEN_THREE;
            case P_FOUR: return P_THREE;
            case P_OPEN_THREE: return P_OPEN_TWO;
            case P_THREE: return P_TWO;
            case P_OPEN_TWO:
            case P_TWO: return P_ONE;
            default: return P_NONE;
        }
    }

    bool exact_;
    std::vector<uint8_t> memo_;
};

// Hand-picked; only orders moves.
// One entry per Pattern, in the order of the enum.
constexpr int VALUE[P_FIVE + 1] = {0, 1, 3, 10, 12, 40, 50, 160, 400};

}  // namespace

PatternTables::PatternTables(Rule rule)
    : line(size_t(1) << KEY_BITS), cellClass(1 << 16), cellValue(1 << 16),
      combo(1 << 16), evalToMove(1 << 16), evalWaiting(1 << 16) {
    // Table 1: from a line key to the patterns of both colours. The key is translated into two
    // base-3 lines, one per point of view: the opponent's stones and the edge of the board both
    // simply block.
    LineClassifier classifier(rule);
    for (uint32_t key = 0; key < line.size(); ++key) {
        int code[2] = {POW3[CENTRE], POW3[CENTRE]};
        for (int i = 0; i < 2 * LINE_REACH; ++i) {
            int state = key >> (2 * i) & 3;
            if (!state) continue;
            int place = POW3[i < LINE_REACH ? i : i + 1];
            code[0] += place * (state == 1 ? 1 : 2);
            code[1] += place * (state == 2 ? 1 : 2);
        }
        line[key] = uint8_t(classifier.classify(code[0]) | classifier.classify(code[1]) << 4);
    }

    // Number the combinations by their patterns in ascending order.
    // Table 2: from the packed patterns of the four directions to everything else. Which direction
    // has which pattern does not matter, so the learned weights are stored per sorted combination:
    // C(9+4-1, 4) = 495 of them instead of 9^4.
    std::vector<uint16_t> sortedIndex(1 << 16);
    uint16_t next = 0;
    for (int a = 0; a < PATTERN_COUNT; ++a)
        for (int b = a; b < PATTERN_COUNT; ++b)
            for (int c = b; c < PATTERN_COUNT; ++c)
                for (int d = c; d < PATTERN_COUNT; ++d) sortedIndex[a | b << 4 | c << 8 | d << 12] = next++;
    const EvalWeights& weights = evalWeights(rule);
    const OrderWeights& orders = orderWeights(rule);
    for (auto& byside : order)
        for (auto& values : byside) values.resize(1 << 16);

    for (uint32_t packed = 0; packed < cellClass.size(); ++packed) {
        int count[16] = {}, value = 0;
        for (int d = 0; d < 4; ++d) {
            int p = packed >> (4 * d) & 15;
            ++count[p];
            if (p <= P_FIVE) value += VALUE[p];
        }
        // Two fours in different directions are as good as an open four: the opponent can block
        // only one of them.
        uint8_t c = C_NONE;
        if (count[P_FIVE]) c = C_FIVE;
        else if (count[P_OPEN_FOUR] || count[P_FOUR] >= 2) c = C_OPEN_FOUR;
        else if (count[P_FOUR]) c = count[P_OPEN_THREE] ? C_FOUR_THREE : C_FOUR;
        else if (count[P_OPEN_THREE]) c = count[P_OPEN_THREE] >= 2 ? C_DOUBLE_THREE : C_OPEN_THREE;
        cellClass[packed] = c;
        cellValue[packed] = int16_t(value);

        std::array<int, 4> p;
        for (int d = 0; d < 4; ++d) p[d] = packed >> (4 * d) & 15;
        std::sort(p.begin(), p.end());
        // Packed values containing an unused pattern number never occur.
        if (p[3] >= PATTERN_COUNT) continue;
        combo[packed] = sortedIndex[p[0] | p[1] << 4 | p[2] << 8 | p[3] << 12];
        evalToMove[packed] = weights.cell[0][combo[packed]];
        evalWaiting[packed] = weights.cell[1][combo[packed]];
        for (int defending : {0, 1})
            for (int side : {0, 1}) order[defending][side][packed] = orders.cell[defending][side][combo[packed]];
    }
}

const PatternTables& PatternTables::get(Rule rule) {
    if (rule == Rule::Freestyle) {
        static const PatternTables freestyle(Rule::Freestyle);
        return freestyle;
    }
    static const PatternTables standard(Rule::Standard);
    return standard;
}
