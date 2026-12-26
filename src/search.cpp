#include "search.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <new>

#include "eval.h"

namespace {

enum Bound : uint8_t { NONE, UPPER, LOWER, EXACT };
constexpr int INF = 32000;
constexpr int MAX_MOVES = MAX_SIZE * MAX_SIZE;
constexpr int ROOT_WIDTH = 60;
constexpr int NODE_WIDTH = 12;
// Pruning settings, found by matches. Scores are in units of EVAL_SCALE.
constexpr double REDUCTION_DIVISOR = 2.0;
constexpr int LATE_MOVE_BASE = 6;
constexpr int LATE_MOVE_DEPTH = 8;
constexpr int AHEAD_MARGIN = 800;  // per ply of remaining depth
constexpr int AHEAD_DEPTH = 6;
constexpr uint64_t LEAF_VCF_NODES = 200;

// Mate scores are stored relative to the node, not the root.
int toTable(int s, int ply) { return s >= SCORE_MATE_BOUND ? s + ply : s <= -SCORE_MATE_BOUND ? s - ply : s; }
int fromTable(int s, int ply) { return s >= SCORE_MATE_BOUND ? s - ply : s <= -SCORE_MATE_BOUND ? s + ply : s; }

}  // namespace

void Searcher::setHashBytes(size_t bytes) {
    if (bytes == hashBytes_) return;
    hashBytes_ = bytes;
    table_.reset();
}

void Searcher::clear() {
    table_.reset();
    solver_.clear();
    std::fill_n(&history_[0][0], 2 * BOARD_CELLS, 0);
}

bool Searcher::outOfBudget() {
    if (stopped_) return true;
    if (limits_.maxNodes && nodes_ >= limits_.maxNodes) return stopped_ = true;
    if (nodes_ < nextClockCheck_) return false;
    nextClockCheck_ = nodes_ + 256;
    if (Limits::Clock::now() - limits_.start >= std::chrono::milliseconds(limits_.hardMs))
        stopped_ = true;
    return stopped_;
}

// Precondition: neither side can complete five right now, and the side to move
// has no open four. Writes moves in descending order of promise, returns their number.
int Searcher::generate(const Board& b, Move* moves, Cell ttMove, int ply) const {
    Color us = b.sideToMove(), them = ~us;
    int n = 0;
    auto add = [&](Cell c) {
        int order = 2 * b.cellValue(us, c) + b.cellValue(them, c);
        order += 200 * b.cellClass(us, c) + 100 * b.cellClass(them, c);
        order += history_[us][c] / 64;
        if (c == killers_[ply][0]) order += 150;
        else if (c == killers_[ply][1]) order += 100;
        if (c == ttMove) order = 1 << 30;
        if (ply == 0 && refuted_[c]) order = -(1 << 30);
        moves[n++] = {c, order};
    };

    if (b.count(them, C_OPEN_FOUR)) {
        b.forEachDefence(add);
    } else {
        for (Cell c : b.cells())
            if (b.empty(c) && (b.nearStone(c) || c == ttMove)) add(c);
        if (n == 0)
            for (Cell c : b.cells())
                if (b.empty(c)) add(c);
    }

    // The root keeps all moves, see negamax().
    int width = ply == 0 ? n : std::min(n, NODE_WIDTH);
    std::partial_sort(moves, moves + width, moves + n, [](const Move& a, const Move& c) {
        return a.order != c.order ? a.order > c.order : a.cell < c.cell;
    });
    return width;
}

int Searcher::negamax(Board& b, int alpha, int beta, int depth, int ply) {
    ++nodes_;
    if (outOfBudget()) return 0;
    if (b.full()) return 0;

    Color us = b.sideToMove(), them = ~us;
    if (b.count(us, C_FIVE)) {
        if (ply == 0) rootMove_ = b.find(us, C_FIVE);
        return SCORE_MATE - ply - 1;
    }
    if (ply >= MAX_PLY) return evaluate(b);
    if (b.count(them, C_FIVE)) {
        // Only one reply can hold; it costs no depth.
        Cell block = b.find(them, C_FIVE);
        if (ply == 0) rootMove_ = block;
        if (b.count(them, C_FIVE) > 1) return -(SCORE_MATE - ply - 2);
        b.play(block);
        int score = -negamax(b, -beta, -alpha, depth, ply + 1);
        b.undo();
        return score;
    }
    if (b.count(us, C_OPEN_FOUR)) {
        if (ply == 0) rootMove_ = b.find(us, C_OPEN_FOUR);
        return SCORE_MATE - ply - 3;
    }
    if (depth <= 0) {
        depth = 0;
        // Look for a win by fours only where there is a four to play and the
        // static score does not already suffice.
        int score = evaluate(b);
        bool threatened = b.count(them, C_OPEN_FOUR) > 0;
        bool haveFour = b.count(us, C_FOUR) || b.count(us, C_FOUR_THREE);
        if (!threatened && (score >= beta || !haveFour)) return score;
        // The score means little under an open-four threat: search the defences.
        if (threatened) depth = 1;
    }

    // No win faster than 5 plies exists from here.
    if (ply > 0) {
        beta = std::min(beta, SCORE_MATE - ply - 5);
        if (alpha >= beta) return beta;
    }

    uint64_t hash = b.hash();
    Entry& entry = table_[hash & (entryCount_ - 1)];
    Cell ttMove = NO_CELL;
    if (entry.bound != NONE && entry.key == hash) {
        ttMove = entry.move;
        if (ply > 0 && entry.depth >= depth) {
            int s = fromTable(entry.score, ply);
            if (entry.bound == EXACT || (entry.bound == LOWER && s >= beta) ||
                (entry.bound == UPPER && s <= alpha))
                return s;
        }
    }

    if (depth == 0) {
        uint64_t before = solver_.nodes();
        ThreatSolver::Win win = solver_.vcf(b, LEAF_VCF_NODES);
        nodes_ += solver_.nodes() - before;
        int score = win ? SCORE_MATE - ply - win.plies : evaluate(b);
        // A deeper entry for this position is worth more, unless we found a win.
        if (win || entry.key != hash) entry = {hash, int16_t(toTable(score, ply)), win.move, 0, EXACT, 0};
        return score;
    }

    bool defending = b.count(them, C_OPEN_FOUR) > 0;
    bool narrow = ply > 0 && beta - alpha == 1 && std::abs(beta) < SCORE_MATE_BOUND;
    if (narrow && !defending && depth <= AHEAD_DEPTH && !b.count(them, C_FOUR_THREE)) {
        // So far ahead that the opponent is not expected to catch up in time.
        int eval = evaluate(b);
        if (eval - AHEAD_MARGIN * depth >= beta) return eval;
    }

    Move moves[MAX_MOVES];
    int n = generate(b, moves, ttMove, ply);
    int best = -INF, originalAlpha = alpha;
    Cell bestMove = NO_CELL;

    for (int i = 0; i < n; ++i) {
        // At the root, look past the most promising moves only if all of those lose.
        if (ply == 0 && i >= ROOT_WIDTH && best > -SCORE_MATE_BOUND) break;
        Cell c = moves[i].cell;
        bool quiet = !defending && b.cellClass(us, c) < C_OPEN_THREE &&
                     b.cellClass(them, c) < C_OPEN_THREE;
        // Late quiet moves near the leaves are not worth a look.
        if (narrow && quiet && i > 0 && best > -SCORE_MATE_BOUND && depth <= LATE_MOVE_DEPTH &&
            i >= LATE_MOVE_BASE + depth * depth / 2)
            continue;
        b.play(c);
        int score;
        if (ply == 0 && refuted_[c]) {
            score = refuted_[c];
        } else if (i == 0) {
            score = -negamax(b, -beta, -alpha, depth - 1, ply + 1);
        } else {
            int reduction = 0;
            if (depth >= 2 && quiet && i >= 2) {
                reduction = int(0.5 + std::log(depth) * std::log(i + 1) / REDUCTION_DIVISOR) + narrow;
                reduction = std::min(reduction, depth - 1);
            }
            score = -negamax(b, -alpha - 1, -alpha, depth - 1 - reduction, ply + 1);
            if (score > alpha && reduction)
                score = -negamax(b, -alpha - 1, -alpha, depth - 1, ply + 1);
            if (score > alpha && score < beta)
                score = -negamax(b, -beta, -alpha, depth - 1, ply + 1);
        }
        b.undo();
        if (stopped_) return 0;

        if (score > best) {
            best = score;
            bestMove = c;
            if (ply == 0 && (i == 0 || score > alpha)) {
                rootMove_ = c;
                rootScore_ = score;
            }
        }
        alpha = std::max(alpha, score);
        if (alpha >= beta) {
            if (killers_[ply][0] != c) {
                killers_[ply][1] = killers_[ply][0];
                killers_[ply][0] = c;
            }
            int bonus = std::min(depth * depth, 400) * 16;
            history_[us][c] += bonus - history_[us][c] * (bonus / 16) / 1024;
            break;
        }
    }

    Bound bound = best >= beta ? LOWER : best > originalAlpha ? EXACT : UPPER;
    entry = {hash, int16_t(toTable(best, ply)), bestMove, int8_t(depth), bound, 0};
    return best;
}

SearchResult Searcher::search(const Board& position, const Limits& limits) {
    limits_ = limits;
    nodes_ = nextClockCheck_ = 0;
    stopped_ = false;
    SearchResult result;
    if (position.full()) return result;
    if (position.stones() == 0) {
        result.move = toCell(position.size() / 2, position.size() / 2);
        return result;
    }

    if (!table_) {
        // calloc, so that untouched pages cost neither time nor memory.
        entryCount_ = std::bit_floor(std::max<size_t>(hashBytes_ / sizeof(Entry), 1024));
        table_.reset(static_cast<Entry*>(std::calloc(entryCount_, sizeof(Entry))));
        if (!table_) throw std::bad_alloc();
    }
    std::fill_n(refuted_, BOARD_CELLS, 0);
    std::fill_n(&killers_[0][0], 2 * (MAX_PLY + 1), NO_CELL);
    for (auto& color : history_)
        for (int& h : color) h /= 4;

    Board b = position;
    Color us = b.sideToMove(), them = ~us;
    // With an immediate win or a single legal defence there is nothing to think about.
    bool forced = b.count(us, C_FIVE) || b.count(them, C_FIVE) || b.count(us, C_OPEN_FOUR);

    // Fallback in case the budget runs out before the first move is searched.
    if (!forced) {
        Move moves[MAX_MOVES];
        generate(b, moves, NO_CELL, 0);
        result.move = moves[0].cell;
    }

    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Limits::Clock::now() - limits.start)
            .count();
    };
    auto solveThreats = [&](Board& p) {
        uint64_t budget = limits.maxNodes ? limits.maxNodes / 16 : limits.maxDepth < 64 ? 200000 : UINT64_MAX;
        uint64_t before = solver_.nodes();
        auto deadline = std::min(Limits::Clock::now() + std::chrono::microseconds(limits.softMs * 1000 / 16),
                                 limits.start + std::chrono::milliseconds(limits.hardMs));
        ThreatSolver::Win win = solver_.vct(p, budget, deadline);
        nodes_ += solver_.nodes() - before;
        return win;
    };
    bool verified[BOARD_CELLS] = {};
    if (!forced) {
        // Look for a forced win before spending the time on a general search.
        ThreatSolver::Win win = solveThreats(b);
        if (win) {
            result.move = win.move;
            result.score = SCORE_MATE - win.plies;
            result.nodes = nodes_;
            result.ms = elapsed();
            return result;
        }
    }
    int maxDepth = forced ? 1 : std::clamp(limits.maxDepth, 1, 100);
    for (int depth = 1; depth <= maxDepth; ++depth) {
        rootMove_ = NO_CELL;
        int score = negamax(b, -INF, INF, depth, 0);
        if (rootMove_ != NO_CELL) {
            // The previous best is searched first, so a partial iteration is usable too.
            result.move = rootMove_;
            result.score = stopped_ ? rootScore_ : score;
        }
        if (stopped_) break;
        result.depth = depth;
        // Does the chosen move allow the opponent a forced win? If so, choose again.
        if (!forced && depth >= 3 && std::abs(score) < SCORE_MATE_BOUND && !verified[result.move]) {
            verified[result.move] = true;
            b.play(result.move);
            ThreatSolver::Win win = solveThreats(b);
            b.undo();
            if (win) {
                refuted_[result.move] = -(SCORE_MATE - win.plies - 1);
                --depth;
                continue;
            }
        }
        // Keep searching when losing: distant moves are not considered, so there may
        // be a defence, and a deeper search finds the most stubborn one.
        if (score >= SCORE_MATE_BOUND || score <= -SCORE_MATE + depth) break;
        if (elapsed() * 2 >= limits.softMs) break;
        if (b.stones() + depth >= b.size() * b.size()) break;
    }
    result.nodes = nodes_;
    result.ms = elapsed();
    return result;
}
