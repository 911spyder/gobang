// The board, and everything about the position that is kept up to date move by move.
//
// A stone changes what at most 40 cells see (5 to each side in 4 directions). Playing or undoing
// one therefore updates just those cells, and the search can read tactical facts ("can anyone
// complete five?") and the static score at any node for free.
//
//   put()/undo() -> toggle(): for each of the 40 cells
//       key_ (what the line looks like)
//       -> refresh(): packed_ (its patterns)
//       -> account(): count_, threats_, eval sums (totals over the board)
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
// Cells are indices into a 32 x 32 array with a border of PAD cells, so that looking 5 cells in
// any direction never leaves the array, and a step in a direction is a plain addition.
constexpr int STRIDE = 32;
constexpr int PAD = LINE_REACH;
constexpr int BOARD_CELLS = STRIDE * STRIDE;
// Right, down, down-right, down-left.
constexpr int DIRS[4] = {1, STRIDE, STRIDE + 1, STRIDE - 1};

constexpr Cell toCell(int x, int y) { return Cell((y + PAD) * STRIDE + x + PAD); }
constexpr int cellX(Cell c) { return c % STRIDE - PAD; }
constexpr int cellY(Cell c) { return c / STRIDE - PAD; }

// Position with incrementally maintained patterns, class counts and evaluation.
class Board {
public:
    // An empty board of size x size, black to move.
    Board(int size, Rule rule);

    int size() const { return size_; }
    Rule rule() const { return rule_; }
    int stones() const { return int(history_.size()); }
    bool full() const { return stones() == size_ * size_; }
    Color sideToMove() const { return side_; }
    // For setting up positions; the search always alternates.
    void setSideToMove(Color c) { side_ = c; }
    // Zobrist hash: identifies the position regardless of the order in which it was reached. Rule
    // and board size are not included, so tables must be cleared when those change.
    uint64_t hash() const { return hash_ ^ (side_ == WHITE ? SIDE_KEY : 0); }

    bool onBoard(int x, int y) const { return x >= 0 && y >= 0 && x < size_ && y < size_; }
    bool empty(Cell c) const { return state_[c] == 0; }
    // 0 empty, 1 black, 2 white, 3 off the board
    int state(Cell c) const { return state_[c]; }

    void play(Cell c) { put(c, side_); }  // side to move plays
    void put(Cell c, Color color);        // the other colour moves next
    void undo();                          // side to move becomes the undone colour
    // All stones, in the order they were placed.
    const std::vector<Cell>& moves() const { return history_; }
    Cell lastMove() const { return history_.empty() ? NO_CELL : history_.back(); }

    // The following describe an empty cell, supposing `color` played there.
    CellClass cellClass(Color color, Cell c) const {
        return CellClass(tables_->cellClass[packed_[color][c]]);
    }
    int cellValue(Color color, Cell c) const { return tables_->cellValue[packed_[color][c]]; }
    // How promising the move is for the side to move, in units of ORDER_SCALE (eval.h).
    int cellOrder(bool defending, Cell c) const {
        return tables_->order[defending][0][packed_[side_][c]] + tables_->order[defending][1][packed_[~side_][c]];
    }
    int combo(Color color, Cell c) const { return tables_->combo[packed_[color][c]]; }
    // What the cell sees in direction DIRS[dir], see patterns.h.
    uint32_t lineKey(Cell c, int dir) const { return key_[c][dir]; }
    // Is there a stone within two cells, diagonals included?
    bool nearStone(Cell c) const { return near_[c] != 0; }

    // Totals over all empty cells.
    // How many empty cells have this class for this colour.
    int count(Color color, CellClass k) const { return count_[color][k]; }
    // Sums of the learned weights; which one applies depends on whose turn it is.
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

    // If the side to move played c, would the opponent's open four at `threat` be gone?
    bool stops(Cell c, Cell threat) const;

    // When the opponent has an open-four cell and nobody can complete five, visits every move that
    // might not lose at once, row by row; possibly none. We must play a four, or take away every
    // open four being threatened. An open three can usually be stopped at two to four cells only,
    // so leaving out the rest saves a search most of its work.
    template <class Visit>
    void forEachDefence(Visit visit) const {
        uint64_t moves[WORDS] = {};
        auto mark = [&](Cell c) { moves[c / 64] |= uint64_t(1) << (c % 64); };
        forEachThreat(side_, [&](Cell c) {
            if (cellClass(side_, c) >= C_FOUR) mark(c);
        });
        // What stops all threats stops this one, so it is enough to try the cells it sees.
        Cell threat = find(~side_, C_OPEN_FOUR);
        auto stopsAll = [&](Cell c) {
            for (int w = 0; w < WORDS; ++w)
                for (uint64_t bits = threats_[~side_][w]; bits; bits &= bits - 1) {
                    Cell t = Cell(w * 64 + std::countr_zero(bits));
                    if (cellClass(~side_, t) == C_OPEN_FOUR && !stops(c, t)) return false;
                }
            return true;
        };
        if (stopsAll(threat)) mark(threat);
        for (int d : DIRS)
            for (int k = -LINE_REACH; k <= LINE_REACH; ++k) {
                Cell c = Cell(threat + k * d);
                if (k != 0 && empty(c) && stopsAll(c)) mark(c);
            }
        for (int w = 0; w < WORDS; ++w)
            for (uint64_t bits = moves[w]; bits; bits &= bits - 1) visit(Cell(w * 64 + std::countr_zero(bits)));
    }

private:
    // Size of the threat bitsets.
    static constexpr int WORDS = BOARD_CELLS / 64;
    // An arbitrary number mixed into the hash when white is to move.
    static constexpr uint64_t SIDE_KEY = 0x9d39247e33776d41ull;

    // See board.cpp.
    void toggle(Cell c, Color color, int nearDelta);
    void account(Cell c, int sign);
    void refresh(Cell c, int dir);

    int size_;
    Rule rule_;
    // Shared, never null.
    const PatternTables* tables_;
    Color side_ = BLACK;
    // Hash of the stones only; hash() adds the side to move.
    uint64_t hash_ = 0;
    int evalToMove_[2] = {};
    int evalWaiting_[2] = {};
    int count_[2][C_COUNT] = {};
    uint64_t threats_[2][WORDS] = {};  // cells of class C_OPEN_THREE or stronger
    // See state().
    uint8_t state_[BOARD_CELLS];
    // Number of stones within two cells.
    uint8_t near_[BOARD_CELLS] = {};
    // Per colour and cell: the patterns of the four directions, 4 bits each. Valid for empty cells
    // only.
    uint16_t packed_[2][BOARD_CELLS] = {};
    // Per cell and direction: the line key, see patterns.h. Kept valid for occupied cells too.
    uint32_t key_[BOARD_CELLS][4] = {};
    // Stones in the order they were placed, for undo().
    std::vector<Cell> history_;
    std::vector<Cell> cells_;
};
