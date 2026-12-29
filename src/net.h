// A small neural network that corrects the static evaluation.
//
// The evaluation in eval.h adds up one number per empty cell, so it cannot see how different parts
// of the board work together. The network adds up NET_DIM numbers per cell instead, for either
// player's point of view, and then a few fully connected layers judge the sums:
//
//   cell  = table[line, right] + table[line, down] + table[...] + table[...]
//   total = sum over the empty cells of clip(cell)
//   local = sum over the regions of max(0, layer(own total in the region, opponent's))
//   log-odds of winning = static evaluation + head(local, own total, opponent's total)
//
// The clipping is what makes this more than a sum over lines: what a line is worth then depends
// on the other lines through the same cell. In the same way, the regions, squares of 3x3 cells,
// show whether strong cells are close together. All regions share one layer.
//
// Trained by tools/train_net.py, which documents the details. Applying it is fast because a stone
// only changes the 40 cells that see it. NetState keeps the totals of the last position it was
// asked about and works out the difference to the next one, region by region.
#pragma once
#include <cstdint>
#include <filesystem>
#include <utility>
#include <vector>

#include "board.h"

constexpr int NET_DIM = 32;
constexpr int NET_HIDDEN = 32;
constexpr int NET_LOCAL = 32;    // numbers per region
constexpr int REGION_WIDTH = 3;  // in cells
constexpr int MAX_REGIONS = ((MAX_SIZE + REGION_WIDTH - 1) / REGION_WIDTH) * ((MAX_SIZE + REGION_WIDTH - 1) / REGION_WIDTH);

struct Net {
    // The table's rows, in units of 1 / 1016. There is one for each unordered pair of half lines,
    // as a line means the same in both directions.
    struct alignas(64) Row {
        int16_t v[NET_DIM];
    };
    std::vector<Row> table;
    // The number of a half line, by colour, side (before or after the centre) and the side's 10
    // bits of the line key (patterns.h). Looking up halves keeps these tables tiny: a single one
    // for whole lines takes megabytes, and waiting for memory would dominate everything else.
    uint16_t half[2][2][1 << KEY_BITS / 2];

    const Row& row(int side, uint32_t key) const {
        uint32_t a = half[side][0][key & ((1 << KEY_BITS / 2) - 1)], b = half[side][1][key >> KEY_BITS / 2];
        if (a > b) std::swap(a, b);
        return table[b * (b + 1) / 2 + a];
    }

    // The weights of the regions' layer and of the head, by input and then output, which suits
    // vector instructions.
    alignas(64) float weight0[2 * NET_DIM][NET_LOCAL];
    alignas(64) float weight1[NET_LOCAL + 2 * NET_DIM][NET_HIDDEN];
    alignas(64) float weight2[NET_HIDDEN][NET_HIDDEN];
    alignas(64) float weight3[NET_HIDDEN];
    float bias0[NET_LOCAL], bias1[NET_HIDDEN], bias2[NET_HIDDEN], bias3;

    // False if the file is missing or does not fit this engine.
    bool load(const std::filesystem::path& file);
    // Fills `half`. Each half line is given as 5 cells, nearest first: 0 empty, 1 own, 2 opponent,
    // 3 off the board.
    void numberHalves(const std::vector<uint8_t>& cells);
};

// The network's view of one position, moved along from evaluation to evaluation.
class NetState {
public:
    // Null switches the network off.
    void setNet(const Net* net) { net_ = net, size_ = 0; }
    bool active() const { return net_ != nullptr; }
    // Like ::evaluate(), plus the correction.
    int evaluate(const Board& b);

private:
    void reset(const Board& b);
    void update(const Board& b);
    void touch(const Board& b, Cell stone);
    void open(Cell c);
    void judgeRegion(Color us, int region);
    // Adds (sign = 1) or removes (sign = -1) a cell's clipped numbers from its region's totals.
    template <int Sign>
    void account(Cell c);

    const Net* net_ = nullptr;
    int size_ = 0;  // of the board; 0: nothing computed yet
    alignas(64) int16_t cell_[BOARD_CELLS][2][NET_DIM];
    alignas(64) int16_t total_[MAX_REGIONS][2][NET_DIM];
    // The regions' numbers by side to move, and whether they are out of date.
    alignas(64) float local_[2][MAX_REGIONS][NET_LOCAL];
    bool stale_[2][MAX_REGIONS];
    int regions_ = 0;
    uint8_t regionOf_[BOARD_CELLS];
    uint32_t key_[BOARD_CELLS][4];
    bool counted_[BOARD_CELLS];  // is the cell part of the totals?
    std::vector<int> stones_;    // cell * 2 + colour, in the order played
    std::vector<Cell> open_;     // cells taken out of the totals during an update
    // A table row that a cell has to add, and one to remove.
    struct Change {
        int16_t* cell;
        const Net::Row *add, *remove;
    };
    std::vector<Change> changes_;
};
