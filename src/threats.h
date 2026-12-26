// Finds wins that can be forced by threats.
//
// A player who only makes threats leaves the opponent very few replies, so such lines can be
// followed much further than a general search could. Two kinds are searched:
//
//   VCF, victory by continuous fours: every attacking move makes a four, and there is exactly
//        one reply. Very cheap; used at the leaves of the main search.
//   VCT, victory by continuous threats: open threes are allowed too. The defender then has
//        several replies, and all of them must lose. Used for the root position, and to check
//        that a move does not hand the opponent such a win.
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

    // Allocates about 3 MB of tables.
    ThreatSolver();
    // Must be called when the rule or board size changes.
    void clear();

    // Victory by continuous fours.
    Win vcf(Board& b, uint64_t maxNodes);
    // Victory by continuous threats: fours and open threes.
    // Stops at whichever limit is reached first.
    Win vct(Board& b, uint64_t maxNodes, Clock::time_point deadline);

    uint64_t nodes() const { return nodes_; }  // since construction

private:
    struct Entry {
        uint64_t key = 0;
        int16_t plies = 0;  // of the win; 0: none within `depth`
        Cell move = NO_CELL;
        int32_t depth = 0;
    };

    // The recursive searches; attack() and defend() call each other in turn. `depth` is the
    // number of moves the attacker may still make.
    Win fours(Board& b, int depth);
    Win attack(Board& b, int depth);
    int defend(Board& b, int depth);
    bool exhausted();

    std::vector<uint64_t> noFours_;  // positions proven to have no VCF
    // Results of attack().
    std::vector<Entry> threats_;
    uint64_t nodes_ = 0;
    // Budget of the current call, as a value of nodes_.
    uint64_t nodeLimit_ = 0;
    Clock::time_point deadline_;
    bool stopped_ = false;    // the budget of the current call is used up
    bool truncated_ = false;  // some line was cut short, so failure is no proof
};
