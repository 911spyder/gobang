#pragma once
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>

#include "threats.h"

constexpr int SCORE_MATE = 30000;
constexpr int SCORE_MATE_BOUND = 29000;  // beyond this: a win or loss found by search
constexpr int MAX_PLY = 256;

struct Limits {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start = Clock::now();
    int64_t softMs = 1000;  // do not start another iteration after about this
    int64_t hardMs = 1000;  // abort the search at this point
    uint64_t maxNodes = 0;  // 0: unlimited
    int maxDepth = 64;
};

struct SearchResult {
    Cell move = NO_CELL;
    int score = 0;  // for the side to move; a win in n plies is SCORE_MATE - n
    int depth = 0;
    uint64_t nodes = 0;
    int64_t ms = 0;
};

class Searcher {
public:
    // Takes effect at the next search; at most this many bytes are used.
    void setHashBytes(size_t bytes);
    void clear();  // forget everything, e.g. for a new game or rule
    SearchResult search(const Board& position, const Limits& limits);

private:
    struct Entry {
        uint64_t key;
        int16_t score;
        Cell move;
        int8_t depth;
        uint8_t bound;
        uint16_t unused;
    };
    static_assert(sizeof(Entry) == 16);
    struct Move {
        Cell cell;
        int order;
    };
    struct Free {
        void operator()(void* p) const { std::free(p); }
    };

    int negamax(Board& b, int alpha, int beta, int depth, int ply);
    int generate(const Board& b, Move* moves, Cell ttMove, int ply) const;
    bool outOfBudget();

    size_t hashBytes_ = size_t(64) << 20;
    size_t entryCount_ = 0;
    std::unique_ptr<Entry[], Free> table_;
    int history_[2][BOARD_CELLS] = {};
    Cell killers_[MAX_PLY + 1][2] = {};
    Limits limits_;
    uint64_t nodes_ = 0;
    uint64_t nextClockCheck_ = 0;
    ThreatSolver solver_;
    bool stopped_ = false;
    int refuted_[BOARD_CELLS] = {};  // scores of root moves proven to lose, else 0
    Cell rootMove_ = NO_CELL;
    int rootScore_ = 0;
};
