#include "board.h"

#include <algorithm>
#include <array>
#include <cassert>

namespace {

// One random number per colour and cell. The hash of a position is the XOR of the numbers of its
// stones, so adding and removing a stone are the same cheap operation. The seed is fixed, which
// keeps searches reproducible.
const auto ZOBRIST = [] {
    std::array<std::array<uint64_t, BOARD_CELLS>, 2> keys{};
    uint64_t seed = 0x676f62616e67ull;
    for (auto& color : keys)
        for (auto& k : color) {  // splitmix64
            uint64_t z = seed += 0x9e3779b97f4a7c15ull;
            z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ z >> 27) * 0x94d049bb133111ebull;
            k = z ^ z >> 31;
        }
    return keys;
}();

}  // namespace

Board::Board(int size, Rule rule) : size_(size), rule_(rule), tables_(&PatternTables::get(rule)) {
    assert(size >= MIN_SIZE && size <= MAX_SIZE);
    // Everything is "off the board" at first; then the playable area is opened up.
    std::fill(std::begin(state_), std::end(state_), uint8_t(3));
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            cells_.push_back(toCell(x, y));
            state_[toCell(x, y)] = 0;
        }
    history_.reserve(cells_.size());
    // Compute from scratch once what is later only updated.
    for (Cell c : cells_) {
        for (int d = 0; d < 4; ++d) {
            for (int k = 1; k <= LINE_REACH; ++k) {
                key_[c][d] |= uint32_t(state_[c + k * DIRS[d]]) << keyShift(k);
                key_[c][d] |= uint32_t(state_[c - k * DIRS[d]]) << keyShift(-k);
            }
            uint8_t line = tables_->line[key_[c][d]];
            packed_[BLACK][c] |= uint16_t((line & 15) << (4 * d));
            packed_[WHITE][c] |= uint16_t((line >> 4) << (4 * d));
        }
        account(c, 1);
    }
}

// The bitset holds all cells from C_OPEN_THREE up, so the exact class is checked here.
// Looks up what the threat's cell would see, without playing the move.
bool Board::stops(Cell c, Cell threat) const {
    if (c == threat) return true;
    int dx = cellX(c) - cellX(threat), dy = cellY(c) - cellY(threat);
    if (std::max(std::abs(dx), std::abs(dy)) > LINE_REACH) return false;
    // The direction, numbered as in DIRS, and how far along it.
    int dir, offset = dy ? dy : dx;
    if (dy == 0) dir = 0;
    else if (dx == 0) dir = 1;
    else if (dx == dy) dir = 2;
    else if (dx == -dy) dir = 3;
    else return false;
    Color them = ~side_;
    uint8_t line = tables_->line[key_[threat][dir] ^ uint32_t(side_ + 1) << keyShift(offset)];
    int shift = 4 * dir;
    int pattern = them == BLACK ? line & 15 : line >> 4;
    return tables_->cellClass[(packed_[them][threat] & ~(15 << shift)) | pattern << shift] != C_OPEN_FOUR;
}

Cell Board::find(Color color, CellClass k) const {
    assert(k >= C_OPEN_THREE);
    for (int w = 0; w < WORDS; ++w)
        for (uint64_t bits = threats_[color][w]; bits; bits &= bits - 1) {
            Cell c = Cell(w * 64 + std::countr_zero(bits));
            if (cellClass(color, c) == k) return c;
        }
    return NO_CELL;
}

// Adds (sign = 1) or removes (sign = -1) a cell's contribution to all totals. The threat bit is
// flipped, which works because calls for a cell always alternate between the two.
void Board::account(Cell c, int sign) {
    for (Color color : {BLACK, WHITE}) {
        CellClass k = cellClass(color, c);
        count_[color][k] += sign;
        if (k >= C_OPEN_THREE) threats_[color][c / 64] ^= uint64_t(1) << (c % 64);
        evalToMove_[color] += sign * tables_->evalToMove[packed_[color][c]];
        evalWaiting_[color] += sign * tables_->evalWaiting[packed_[color][c]];
    }
}

// Looks up the patterns of an empty cell again after its line changed. Often nothing changed that
// matters, and then the totals need no update.
void Board::refresh(Cell c, int dir) {
    uint8_t line = tables_->line[key_[c][dir]];
    int shift = 4 * dir;
    uint16_t mask = uint16_t(~(15 << shift));
    uint16_t black = uint16_t((packed_[BLACK][c] & mask) | (line & 15) << shift);
    uint16_t white = uint16_t((packed_[WHITE][c] & mask) | (line >> 4) << shift);
    if (black == packed_[BLACK][c] && white == packed_[WHITE][c]) return;
    account(c, -1);
    packed_[BLACK][c] = black;
    packed_[WHITE][c] = white;
    account(c, 1);
}

// Adds or removes a stone's bits in the keys of all cells that see it.
void Board::toggle(Cell c, Color color, int nearDelta) {
    uint32_t stone = color + 1;
    hash_ ^= ZOBRIST[color][c];
    for (int d = 0; d < 4; ++d)
        for (int k = -LINE_REACH; k <= LINE_REACH; ++k) {
            Cell q = Cell(c + k * DIRS[d]);
            if (k == 0 || state_[q] == 3) continue;
            // Seen from q, the stone is at offset -k. An empty slot is 0, so XOR both adds and
            // removes the stone.
            key_[q][d] ^= stone << keyShift(-k);
            if (state_[q] == 0) refresh(q, d);
        }
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) near_[c + dy * STRIDE + dx] += uint8_t(nearDelta);
}

// The cell itself leaves the totals first: only empty cells count.
void Board::put(Cell c, Color color) {
    assert(state_[c] == 0);
    account(c, -1);
    state_[c] = uint8_t(color + 1);
    toggle(c, color, 1);
    history_.push_back(c);
    side_ = ~color;
}

void Board::undo() {
    Cell c = history_.back();
    Color color = Color(state_[c] - 1);
    history_.pop_back();
    toggle(c, color, -1);
    state_[c] = 0;
    // Undo is last-in first-out, so packed_[c] is still what it was before put().
    account(c, 1);
    side_ = color;
}
