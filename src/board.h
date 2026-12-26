#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "patterns.h"

enum Color : uint8_t { BLACK = 0, WHITE = 1 };
constexpr Color operator~(Color c) { return Color(c ^ 1); }

using Cell = int16_t;
constexpr Cell NO_CELL = -1;

constexpr int MIN_SIZE = 5;
constexpr int MAX_SIZE = 20;
constexpr int STRIDE = 32;
constexpr int PAD = LINE_REACH;
constexpr int BOARD_CELLS = STRIDE * STRIDE;
constexpr int DIRS[4] = {1, STRIDE, STRIDE + 1, STRIDE - 1};

constexpr Cell toCell(int x, int y) { return Cell((y + PAD) * STRIDE + x + PAD); }
constexpr int cellX(Cell c) { return c % STRIDE - PAD; }
constexpr int cellY(Cell c) { return c / STRIDE - PAD; }

// Position with incrementally maintained patterns, class counts and evaluation.
class Board {
public:
    Board(int size, Rule rule);

    int size() const { return size_; }
    Rule rule() const { return rule_; }
    int stones() const { return int(history_.size()); }
    bool full() const { return stones() == size_ * size_; }
    Color sideToMove() const { return side_; }
    void setSideToMove(Color c) { side_ = c; }
    uint64_t hash() const { return hash_ ^ (side_ == WHITE ? SIDE_KEY : 0); }

    bool onBoard(int x, int y) const { return x >= 0 && y >= 0 && x < size_ && y < size_; }
    bool empty(Cell c) const { return state_[c] == 0; }
    // 0 empty, 1 black, 2 white, 3 off the board
    int state(Cell c) const { return state_[c]; }

    void play(Cell c) { put(c, side_); }  // side to move plays
    void put(Cell c, Color color);        // the other colour moves next
    void undo();                          // side to move becomes the undone colour
    Cell lastMove() const { return history_.empty() ? NO_CELL : history_.back(); }

    // The following describe an empty cell, supposing `color` played there.
    CellClass cellClass(Color color, Cell c) const {
        return CellClass(tables_->cellClass[packed_[color][c]]);
    }
    int cellValue(Color color, Cell c) const { return tables_->cellValue[packed_[color][c]]; }
    int combo(Color color, Cell c) const { return tables_->combo[packed_[color][c]]; }
    bool nearStone(Cell c) const { return near_[c] != 0; }

    // Totals over all empty cells.
    int count(Color color, CellClass k) const { return count_[color][k]; }
    int evalToMove(Color color) const { return evalToMove_[color]; }
    int evalWaiting(Color color) const { return evalWaiting_[color]; }

    // All on-board cells, row by row.
    const std::vector<Cell>& cells() const { return cells_; }

    // Visits the empty cells of class C_OPEN_THREE or stronger, row by row.
    template <class Visit>
    void forEachThreat(Color color, Visit visit) const {
        for (int w = 0; w < WORDS; ++w)
            for (uint64_t bits = threats_[color][w]; bits; bits &= bits - 1)
                visit(Cell(w * 64 + std::countr_zero(bits)));
    }

    // First empty cell of this class (C_OPEN_THREE or stronger), or NO_CELL.
    Cell find(Color color, CellClass k) const;

    // When the opponent has an open-four cell and nobody can complete five,
    // visits every move that might not lose at once: we must play a four, or
    // change what that cell sees, else it stays winning.
    template <class Visit>
    void forEachDefence(Visit visit) const {
        Cell threat = find(~side_, C_OPEN_FOUR);
        for (Cell c : cells_) {
            if (!empty(c)) continue;
            int dx = std::abs(cellX(c) - cellX(threat)), dy = std::abs(cellY(c) - cellY(threat));
            bool sees = std::max(dx, dy) <= LINE_REACH && (dx == 0 || dy == 0 || dx == dy);
            if (sees || cellClass(side_, c) >= C_FOUR) visit(c);
        }
    }

private:
    static constexpr int WORDS = BOARD_CELLS / 64;
    static constexpr uint64_t SIDE_KEY = 0x9d39247e33776d41ull;

    void toggle(Cell c, Color color, int nearDelta);
    void account(Cell c, int sign);
    void refresh(Cell c, int dir);

    int size_;
    Rule rule_;
    const PatternTables* tables_;
    Color side_ = BLACK;
    uint64_t hash_ = 0;
    int evalToMove_[2] = {};
    int evalWaiting_[2] = {};
    int count_[2][C_COUNT] = {};
    uint64_t threats_[2][WORDS] = {};  // cells of class C_OPEN_THREE or stronger
    uint8_t state_[BOARD_CELLS];
    uint8_t near_[BOARD_CELLS] = {};
    uint16_t packed_[2][BOARD_CELLS] = {};
    uint32_t key_[BOARD_CELLS][4] = {};
    std::vector<Cell> history_;
    std::vector<Cell> cells_;
};
