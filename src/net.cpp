#include "net.h"

#include <algorithm>
#include <cstring>
#include <fstream>

#include "eval.h"

namespace {
constexpr uint32_t MAGIC = 0x314E4247;
constexpr float TOTAL_SCALE = 1.f / 127 / 8;  // see CELL_SCALE and TOTAL_SCALE in train_net.py

// The next two functions take most of the time, so they use vector instructions explicitly where
// the compiler (GCC or Clang) has a portable notation for them. LANES numbers are handled at once.
#if defined(__GNUC__)
constexpr int LANES = 8;
typedef int16_t Vector __attribute__((vector_size(2 * LANES), aligned(2 * LANES), may_alias));
inline Vector clip(Vector x) {
    x = (x + 4) >> 3;
    x = x > 0 ? x : Vector{};  // comparisons and choices are lane by lane
    return x < 127 ? x : Vector{} + 127;
}
#else
constexpr int LANES = 1;
typedef int16_t Vector;
inline Vector clip(Vector x) { return Vector(std::clamp((x + 4) >> 3, 0, 127)); }
#endif

void replaceRow(int16_t* cell, const int16_t* add, const int16_t* remove) {
    for (int i = 0; i < NET_DIM; i += LANES) {
        Vector sum = *reinterpret_cast<const Vector*>(cell + i);
        sum += *reinterpret_cast<const Vector*>(add + i);
        sum -= *reinterpret_cast<const Vector*>(remove + i);
        *reinterpret_cast<Vector*>(cell + i) = sum;
    }
}

// Clipping to 0..127 lets the total of 400 cells fit 16 bits, taken as unsigned.
template <int Sign>
void addClipped(int16_t* total, const int16_t* cell) {
    for (int i = 0; i < 2 * NET_DIM; i += LANES) {  // both sides
        Vector x = clip(*reinterpret_cast<const Vector*>(cell + i));
        Vector& sum = *reinterpret_cast<Vector*>(total + i);
        if constexpr (Sign > 0) sum += x;
        else sum -= x;
    }
}
}  // namespace

bool Net::load(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    auto read = [&](void* to, size_t bytes) { return bool(in.read(static_cast<char*>(to), std::streamsize(bytes))); };
    uint32_t header[4];
    if (!read(header, sizeof header) || header[0] != MAGIC || header[1] != NET_DIM || header[2] != NET_HIDDEN ||
        header[3] > 1u << KEY_BITS / 2)
        return false;
    std::vector<uint8_t> halves(size_t(header[3]) * LINE_REACH);
    table.resize(size_t(header[3]) * (header[3] + 1) / 2);
    if (!read(halves.data(), halves.size()) || !read(table.data(), table.size() * sizeof(Row))) return false;
    numberHalves(halves);
    // The file has the weights by output and then input.
    auto layer = [&](float* weight, float* bias, int inputs, int outputs) {
        std::vector<float> w(size_t(inputs * outputs));
        if (!read(w.data(), w.size() * 4) || !read(bias, size_t(outputs) * 4)) return false;
        for (int o = 0; o < outputs; ++o)
            for (int i = 0; i < inputs; ++i) weight[i * outputs + o] = w[size_t(o * inputs + i)];
        return true;
    };
    return layer(&weight1[0][0], bias1, 2 * NET_DIM, NET_HIDDEN) && layer(&weight2[0][0], bias2, NET_HIDDEN, NET_HIDDEN) &&
           layer(weight3, &bias3, NET_HIDDEN, 1);
}

void Net::numberHalves(const std::vector<uint8_t>& cells) {
    std::fill_n(&half[0][0][0], sizeof half / sizeof(uint16_t), uint16_t(0));
    for (size_t n = 0; n * LINE_REACH < cells.size(); ++n) {
        uint32_t key[2][2] = {};
        for (int k = 1; k <= LINE_REACH; ++k) {
            uint32_t v = cells[n * LINE_REACH + size_t(k) - 1] & 3;
            uint32_t swapped = v == 1 || v == 2 ? 3 - v : v;
            key[BLACK][0] |= v << keyShift(-k);
            key[BLACK][1] |= v << (keyShift(k) - KEY_BITS / 2);
            key[WHITE][0] |= swapped << keyShift(-k);
            key[WHITE][1] |= swapped << (keyShift(k) - KEY_BITS / 2);
        }
        for (int side : {0, 1})
            for (int end : {0, 1}) half[side][end][key[side][end]] = uint16_t(n);
    }
}

template <int Sign>
void NetState::account(Cell c) {
    addClipped<Sign>(total_[0], cell_[c][0]);
}

void NetState::reset(const Board& b) {
    size_ = b.size();
    stones_.clear();
    std::memset(cell_, 0, sizeof cell_);
    std::memset(total_, 0, sizeof total_);
    std::fill(std::begin(counted_), std::end(counted_), false);
    for (Cell c : b.cells()) {
        for (int d = 0; d < 4; ++d) {
            key_[c][d] = b.lineKey(c, d);
            for (int side : {0, 1})
                for (int i = 0; i < NET_DIM; ++i) cell_[c][side][i] += net_->row(side, key_[c][d]).v[i];
        }
        if (b.empty(c)) account<1>(c), counted_[c] = true;
    }
    for (Cell c : b.moves()) stones_.push_back(c * 2 + b.state(c) - 1);
}

// Takes a cell out of the totals until the end of the update.
void NetState::open(Cell c) {
    if (counted_[c]) account<-1>(c), counted_[c] = false, open_.push_back(c);
}

// Notes what changes in the cells that see this one.
void NetState::touch(const Board& b, Cell stone) {
    open(stone);
    open_.push_back(stone);  // it may have been occupied, and be empty now
    for (int d = 0; d < 4; ++d)
        for (int k = -LINE_REACH; k <= LINE_REACH; ++k) {
            Cell c = Cell(stone + k * DIRS[d]);
            if (k == 0 || b.state(c) == 3) continue;
            uint32_t key = b.lineKey(c, d), old = key_[c][d];
            if (key == old) continue;
            open(c);
            key_[c][d] = key;
            for (int side : {0, 1}) {
                changes_.push_back({cell_[c][side], &net_->row(side, key), &net_->row(side, old)});
#if defined(__GNUC__)
                // Have the rows ready by the time they are needed.
                __builtin_prefetch(changes_.back().add);
                __builtin_prefetch(changes_.back().remove);
#endif
            }
        }
}

void NetState::update(const Board& b) {
    const std::vector<Cell>& moves = b.moves();
    // Successive positions of a search share most of their moves.
    size_t same = 0;
    while (same < moves.size() && same < stones_.size() && stones_[same] == moves[same] * 2 + b.state(moves[same]) - 1)
        ++same;
    open_.clear();
    changes_.clear();
    for (size_t i = same; i < stones_.size(); ++i) touch(b, Cell(stones_[i] / 2));
    stones_.resize(same);
    for (size_t i = same; i < moves.size(); ++i) {
        touch(b, moves[i]);
        stones_.push_back(moves[i] * 2 + b.state(moves[i]) - 1);
    }
    for (const Change& change : changes_) replaceRow(change.cell, change.add->v, change.remove->v);
    for (Cell c : open_)
        if (!counted_[c] && b.empty(c)) account<1>(c), counted_[c] = true;
}

int NetState::evaluate(const Board& b) {
    if (size_ != b.size()) reset(b);
    else update(b);
    const Net& n = *net_;
    Color us = b.sideToMove();
    alignas(64) float x[2 * NET_DIM], h1[NET_HIDDEN], h2[NET_HIDDEN];
    for (int i = 0; i < NET_DIM; ++i) {
        x[i] = float(uint16_t(total_[us][i])) * TOTAL_SCALE;
        x[NET_DIM + i] = float(uint16_t(total_[~us][i])) * TOTAL_SCALE;
    }
    std::copy_n(n.bias1, NET_HIDDEN, h1);
    for (int i = 0; i < 2 * NET_DIM; ++i)
        for (int o = 0; o < NET_HIDDEN; ++o) h1[o] += x[i] * n.weight1[i][o];
    std::copy_n(n.bias2, NET_HIDDEN, h2);
    for (int i = 0; i < NET_HIDDEN; ++i)
        for (int o = 0; o < NET_HIDDEN; ++o) h2[o] += std::max(h1[i], 0.f) * n.weight2[i][o];
    float y = n.bias3;
    for (int i = 0; i < NET_HIDDEN; ++i) y += std::max(h2[i], 0.f) * n.weight3[i];
    int score = ::evaluate(b) + int(std::clamp(y, -20.f, 20.f) * EVAL_SCALE);
    return std::clamp(score, -EVAL_LIMIT, EVAL_LIMIT);
}
