#pragma once
#include <chrono>
#include <cstdint>
#include <vector>

#include "board.h"

// Finds forced wins for the side to move. A reported win is proven; finding
// none proves nothing.
class ThreatSolver {
public:
    struct Win {
        Cell move = NO_CELL;
        int plies = 0;  // the win takes at most this many plies; 0: none found
        explicit operator bool() const { return plies > 0; }
    };
    using Clock = std::chrono::steady_clock;

    ThreatSolver();
    void clear();

    // Victory by continuous fours.
    Win vcf(Board& b, uint64_t maxNodes);
    // Victory by continuous threats: fours and open threes.
    Win vct(Board& b, uint64_t maxNodes, Clock::time_point deadline);

    uint64_t nodes() const { return nodes_; }  // since construction

private:
    struct Entry {
        uint64_t key = 0;
        int16_t plies = 0;  // of the win; 0: none within `depth`
        Cell move = NO_CELL;
        int32_t depth = 0;
    };

    Win fours(Board& b, int depth);
    Win attack(Board& b, int depth);
    int defend(Board& b, int depth);
    bool exhausted();

    std::vector<uint64_t> noFours_;  // positions proven to have no VCF
    std::vector<Entry> threats_;
    uint64_t nodes_ = 0;
    uint64_t nodeLimit_ = 0;
    Clock::time_point deadline_;
    bool stopped_ = false;    // the budget of the current call is used up
    bool truncated_ = false;  // some line was cut short, so failure is no proof
};
