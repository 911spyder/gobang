#include "threats.h"

#include <algorithm>

namespace {

// Longest sequence of fours that is followed.
constexpr int MAX_FOURS = 40;
// Greatest depth tried by the iterative deepening of vct().
constexpr int MAX_VCT_DEPTH = 24;
// Budget for each search for fours inside the search for general threats.
constexpr uint64_t INNER_VCF_NODES = 200;

struct Candidate {
    Cell cell;
    int order;
};

void sortByOrder(std::vector<Candidate>& moves) {
    std::sort(moves.begin(), moves.end(), [](const Candidate& a, const Candidate& b) {
        return a.order != b.order ? a.order > b.order : a.cell < b.cell;
    });
}

}  // namespace

ThreatSolver::ThreatSolver() : noFours_(1 << 17), threats_(1 << 17) {}

void ThreatSolver::clear() {
    std::fill(noFours_.begin(), noFours_.end(), 0);
    std::fill(threats_.begin(), threats_.end(), Entry{});
}

// The clock is read only at every 256th node.
bool ThreatSolver::exhausted() {
    if (stopped_) return true;
    if (nodes_ >= nodeLimit_ || ((nodes_ & 255) == 0 && Clock::now() >= deadline_)) stopped_ = true;
    return stopped_;
}

ThreatSolver::Win ThreatSolver::vcf(Board& b, uint64_t maxNodes) {
    nodeLimit_ = nodes_ + maxNodes;
    deadline_ = Clock::time_point::max();
    stopped_ = truncated_ = false;
    return fours(b, MAX_FOURS);
}

// Attacker to move. Since every reply is forced, this is a plain depth-first search over the
// attacker's fours, and the first win found is returned even if a shorter one exists.
ThreatSolver::Win ThreatSolver::fours(Board& b, int depth) {
    ++nodes_;
    Color us = b.sideToMove(), them = ~us;
    if (b.count(us, C_FIVE)) return {b.find(us, C_FIVE), 1};
    Cell block = NO_CELL;
    if (b.count(them, C_FIVE)) {
        // We must block, so the attack survives only if blocking makes a four.
        if (b.count(them, C_FIVE) > 1) return {};
        block = b.find(them, C_FIVE);
        CellClass k = b.cellClass(us, block);
        if (k < C_FOUR) return {};
        if (k == C_OPEN_FOUR) return {block, 3};
    } else if (b.count(us, C_OPEN_FOUR)) {
        return {b.find(us, C_OPEN_FOUR), 3};
    } else if (!b.count(us, C_FOUR) && !b.count(us, C_FOUR_THREE)) {
        return {};
    }
    if (depth == 0 || exhausted()) {
        truncated_ = true;
        return {};
    }
    uint64_t hash = b.hash();
    // Only failures are remembered; a success ends the search anyway.
    uint64_t& failed = noFours_[hash & (noFours_.size() - 1)];
    if (failed == hash) return {};

    Cell moves[MAX_SIZE * MAX_SIZE];
    int n = 0;
    if (block != NO_CELL) {
        moves[n++] = block;
    } else {
        for (CellClass k : {C_FOUR_THREE, C_FOUR})
            if (b.count(us, k))
                b.forEachThreat(us, [&](Cell c) {
                    if (b.cellClass(us, c) == k) moves[n++] = c;
                });
    }
    bool outer = truncated_;
    truncated_ = false;
    for (int i = 0; i < n; ++i) {
        b.play(moves[i]);
        // The opponent had no five of their own, so blocking is all they can do.
        b.play(b.find(us, C_FIVE));  // the only reply
        Win win = fours(b, depth - 1);
        b.undo();
        b.undo();
        if (win) {
            truncated_ |= outer;
            return {moves[i], win.plies + 2};
        }
        if (stopped_) break;
    }
    // A failure is a fact only if no line below was cut short by the depth or node limit.
    if (!truncated_) failed = hash;
    truncated_ |= outer;
    return {};
}

// Deepens step by step, so short wins are found before long ones and the results stored on the way
// make the next step faster.
ThreatSolver::Win ThreatSolver::vct(Board& b, uint64_t maxNodes, Clock::time_point deadline) {
    nodeLimit_ = nodes_ + maxNodes;
    deadline_ = deadline;
    stopped_ = truncated_ = false;
    for (int depth = 1; depth <= MAX_VCT_DEPTH; ++depth) {
        uint64_t before = nodes_;
        if (Win win = attack(b, depth)) return win;
        if (stopped_ || nodes_ == before) break;
        if (!truncated_) break;  // deeper iterations would see the same tree
        truncated_ = false;
    }
    return {};
}

// Attacker to move.
// One winning move is enough here.
ThreatSolver::Win ThreatSolver::attack(Board& b, int depth) {
    if (exhausted()) return {};
    Color us = b.sideToMove(), them = ~us;

    // Give pure fours a small budget of their own.
    uint64_t limit = nodeLimit_;
    bool outer = truncated_;
    nodeLimit_ = std::min(limit, nodes_ + INNER_VCF_NODES);
    Win win = fours(b, MAX_FOURS);
    nodeLimit_ = limit;
    stopped_ = false;
    truncated_ = outer;
    if (win) return win;
    if (exhausted()) return {};

    // Against an open-four threat only fours keep the initiative.
    CellClass weakest = b.count(them, C_OPEN_FOUR) ? C_FOUR : C_OPEN_THREE;
    Cell block = b.count(them, C_FIVE) ? b.find(them, C_FIVE) : NO_CELL;
    if (b.count(them, C_FIVE) > 1) return {};
    if (depth == 0) {
        truncated_ = true;
        return {};
    }

    uint64_t hash = b.hash();
    Entry& entry = threats_[hash & (threats_.size() - 1)];
    if (entry.key == hash) {
        if (entry.plies) return {entry.move, entry.plies};
        if (entry.depth >= depth) {
            truncated_ = true;
            return {};
        }
    }

    std::vector<Candidate> moves;
    if (block != NO_CELL) {
        if (b.cellClass(us, block) >= C_OPEN_THREE) moves.push_back({block, 0});
    } else {
        b.forEachThreat(us, [&](Cell c) {
            CellClass k = b.cellClass(us, c);
            if (k >= weakest)
                moves.push_back({c, 200 * (k != C_FOUR) + 2 * b.cellValue(us, c) + b.cellValue(them, c)});
        });
        sortByOrder(moves);
    }
    for (const Candidate& m : moves) {
        b.play(m.cell);
        int plies = defend(b, depth - 1);
        b.undo();
        if (plies) {
            win = {m.cell, plies + 1};
            break;
        }
        if (stopped_) return {};
    }
    entry = {hash, int16_t(win.plies), win.move, depth};
    return win;
}

// Defender to move. Returns the length of the attacker's win, 0 if there is none.
// Every reply must lose here. Correctness rests on forEachDefence() leaving out only replies that
// lose at once to the open four being threatened.
int ThreatSolver::defend(Board& b, int depth) {
    ++nodes_;
    Color us = b.sideToMove(), them = ~us;
    if (b.count(us, C_FIVE)) return 0;
    if (int fives = b.count(them, C_FIVE)) {
        if (fives > 1) return 2;
        b.play(b.find(them, C_FIVE));
        Win win = attack(b, depth);
        b.undo();
        return win ? win.plies + 1 : 0;
    }
    // The attack is over: the defender wins first, or the last move threatened nothing.
    if (b.count(us, C_OPEN_FOUR) || !b.count(them, C_OPEN_FOUR)) return 0;

    std::vector<Candidate> moves;
    b.forEachDefence([&](Cell c) {
        moves.push_back({c, 300 * (b.cellClass(us, c) >= C_FOUR) + 2 * b.cellValue(them, c) + b.cellValue(us, c)});
    });
    sortByOrder(moves);
    int longest = 4;  // ignoring the threat loses to an open four
    for (const Candidate& m : moves) {
        b.play(m.cell);
        Win win = attack(b, depth);
        b.undo();
        if (!win) return 0;
        // The defender picks the longest resistance.
        longest = std::max(longest, win.plies + 1);
    }
    return longest;
}
