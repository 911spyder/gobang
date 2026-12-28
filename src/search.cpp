#include "search.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <new>

#include "eval.h"

namespace {

// What a stored score says about the true one. UPPER: at most this, no move reached alpha. LOWER:
// at least this, the search stopped at a move that was good enough.
enum Bound : uint8_t { NONE, UPPER, LOWER, EXACT };
// Larger than any score, but still fits an int16_t.
constexpr int INF = 32000;
constexpr int MAX_MOVES = MAX_SIZE * MAX_SIZE;
// How many candidates are considered. Narrower inner nodes make the search deeper; 16 beat 12
// in matches. See careful_ for the others.
constexpr int ROOT_WIDTH = 60;
constexpr int NODE_WIDTH = 16;
// Pruning settings, found by matches. Scores are in units of EVAL_SCALE.
// Larger: late moves are searched more deeply.
constexpr double REDUCTION_DIVISOR = 2.0;
// Moves that make or prevent a threat are searched one ply less deeply from this one on.
constexpr int LATE_THREAT = 4;
// The same for replies to an open-four threat.
constexpr int LATE_DEFENCE = 3;
// Up to LATE_MOVE_DEPTH, quiet moves after the first BASE + depth^2 / 2 are skipped.
constexpr int LATE_MOVE_BASE = 6;
constexpr int LATE_MOVE_DEPTH = 8;
// Up to AHEAD_DEPTH, a lead of MARGIN * depth over beta ends the search of a node.
constexpr int AHEAD_MARGIN = 800;  // per ply of remaining depth
constexpr int AHEAD_DEPTH = 6;
// The same for being behind alpha.
constexpr int BEHIND_MARGIN = 1000;
constexpr int BEHIND_DEPTH = 5;
// Budget for finding a win by fours at the end of a line.
constexpr uint64_t LEAF_VCF_NODES = 200;

// Mate scores are stored relative to the node, not the root.
// A win "in 9 moves from the root" is stored as "in n moves from here", because the same position
// can be reached at different distances from the root.
int toTable(int s, int ply) { return s >= SCORE_MATE_BOUND ? s + ply : s <= -SCORE_MATE_BOUND ? s - ply : s; }
int fromTable(int s, int ply) { return s >= SCORE_MATE_BOUND ? s - ply : s <= -SCORE_MATE_BOUND ? s + ply : s; }

}  // namespace

// The table itself is allocated at the start of the next search.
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
    // Reading the clock at every node would be slow. 256 nodes take about 0.1 ms.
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
        // Good for us, or good for the opponent and therefore worth taking away. Tactical classes
        // dominate, then come cells that did well elsewhere in the tree. The best move of an
        // earlier search always goes first, and at the root moves already proven to lose go last.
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
        // All other moves lose to an open four.
        b.forEachDefence(add);
    }
    // At the root we have to play something, even if every move loses.
    if (!b.count(them, C_OPEN_FOUR) || (ply == 0 && n == 0)) {
        for (Cell c : b.cells())
            // Moves far from all stones are hardly ever good.
            if (b.empty(c) && (b.nearStone(c) || c == ttMove)) add(c);
        // Only if every cell near a stone is taken.
        if (n == 0)
            for (Cell c : b.cells())
                if (b.empty(c)) add(c);
    }

    sortMoves(moves, moves + std::min(n, ply == 0 ? ROOT_WIDTH : NODE_WIDTH), moves + n);
    return n;
}

// Puts the best moves first, up to `middle`.
void Searcher::sortMoves(Move* first, Move* middle, Move* last) {
    std::partial_sort(first, middle, last, [](const Move& a, const Move& c) {
        // The cell number breaks ties, so that results do not depend on the sort algorithm.
        return a.order != c.order ? a.order > c.order : a.cell < c.cell;
    });
}

// The order of the steps matters: first what is certain and cheap (fives and open fours), then
// what is already known (the table), then guesses (pruning), and only then the moves.
int Searcher::negamax(Board& b, int alpha, int beta, int depth, int ply) {
    ++nodes_;
    if (outOfBudget()) return 0;
    if (b.full()) return 0;

    Color us = b.sideToMove(), them = ~us;
    // Step 1: tactics that can be read off the board. A cell that completes five wins now.
    if (b.count(us, C_FIVE)) {
        if (ply == 0) rootMove_ = b.find(us, C_FIVE);
        return SCORE_MATE - ply - 1;
    }
    if (ply >= MAX_PLY) return staticScore(b, alpha, beta);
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
        // Nobody can complete five, so we make a four with two completing cells, and the opponent
        // can block only one: we win with our second move from here.
        return SCORE_MATE - ply - 3;
    }
    // The end of the line, but the opponent threatens an open four, so we look at the defences.
    bool extended = false;
    // Step 2: the end of the line. Return the static score unless something is going on.
    if (depth <= 0) {
        depth = 0;
        // Look for a win by fours only where there is a four to play and the
        // static score does not already suffice.
        int score = staticScore(b, alpha, beta);
        bool threatened = b.count(them, C_OPEN_FOUR) > 0;
        bool haveFour = b.count(us, C_FOUR) || b.count(us, C_FOUR_THREE);
        if (!threatened && (score >= beta || !haveFour)) return score;
        // The score means little under an open-four threat: search the defences.
        if (threatened) depth = 1, extended = true;
    }

    // No win faster than 5 plies exists from here.
    if (ply > 0) {
        beta = std::min(beta, SCORE_MATE - ply - 5);
        if (alpha >= beta) return beta;
    }

    // Step 3: the transposition table. A stored result can be used if it was searched deeply
    // enough and its bound settles this window. Otherwise its move is still the best first guess.
    // The root never returns early, since it has to produce a move.
    uint64_t hash = b.hash();
    Entry& entry = table_[hash & (entryCount_ - 1)];
    Cell ttMove = NO_CELL;
    if (entry.bound != NONE && entry.key == hash) {
        ttMove = entry.move;
        bool trusted = !careful_ || entry.proven || std::abs(entry.score) < SCORE_MATE_BOUND;
        if (ply > 0 && entry.depth >= depth && trusted) {
            int s = fromTable(entry.score, ply);
            if (entry.bound == EXACT || (entry.bound == LOWER && s >= beta) ||
                (entry.bound == UPPER && s <= alpha))
                return s;
        }
    }

    // End of the line with a four available: try to win by fours, else use the static score.
    if (depth == 0) {
        uint64_t before = solver_.nodes();
        ThreatSolver::Win win = solver_.vcf(b, LEAF_VCF_NODES);
        nodes_ += solver_.nodes() - before;
        int score = win ? SCORE_MATE - ply - win.plies : staticScore(b, alpha, beta);
        // A deeper entry for this position is worth more, unless we found a win.
        if (win || entry.key != hash) entry = {hash, int16_t(toTable(score, ply)), win.move, 0, EXACT, true};
        return score;
    }

    bool defending = b.count(them, C_OPEN_FOUR) > 0;
    // Step 4: pruning. "Narrow" nodes only have to show whether a move is better than the best one
    // known, not by how much. Nearly all nodes are of this kind, and mistakes there are less
    // costly, so risky shortcuts are limited to them.
    bool narrow = ply > 0 && beta - alpha == 1 && std::abs(beta) < SCORE_MATE_BOUND;
    if (narrow && !defending && depth <= AHEAD_DEPTH && !b.count(them, C_FOUR_THREE)) {
        // So far ahead that the opponent is not expected to catch up in time.
        int needed = beta + AHEAD_MARGIN * depth;
        int eval = staticScore(b, needed - 1, needed);
        if (eval >= needed) return eval;
    }
    if (narrow && !defending && depth <= BEHIND_DEPTH && !b.count(us, C_FOUR) && !b.count(us, C_FOUR_THREE)) {
        // So far behind, and without a four to play, that we are not expected to catch up.
        int needed = alpha - BEHIND_MARGIN * depth;
        int eval = staticScore(b, needed, needed + 1);
        if (eval <= needed) return eval;
    }

    Move* moves = &moves_[size_t(ply) * MAX_MOVES];
    // Step 5: search the moves.
    int n = generate(b, moves, ttMove, ply);
    // Nothing stops the open four: they make it, we block one end, and they win at the other.
    if (n == 0) return -(SCORE_MATE - ply - 4);
    int width = ply == 0 ? ROOT_WIDTH : NODE_WIDTH;
    int best = -INF, originalAlpha = alpha;
    Cell bestMove = NO_CELL;

    for (int i = 0; i < n; ++i) {
        // Look past the most promising moves only if all of those lose, and until one does not.
        if (i >= width) {
            if (best > -SCORE_MATE_BOUND || (ply > 0 && !careful_)) break;
            if (i == width) sortMoves(moves + i, moves + n, moves + n);
        }
        Cell c = moves[i].cell;
        // Neither makes a threat nor prevents one stronger than an open three. Most cells near the
        // stones prevent some three, so counting those as threats would exempt nearly every move
        // from pruning.
        bool quiet = !defending && b.cellClass(us, c) < C_OPEN_THREE &&
                     b.cellClass(them, c) < C_DOUBLE_THREE;
        // Late quiet moves near the leaves are not worth a look. They are only skipped once
        // some move is known not to lose.
        if (narrow && quiet && i > 0 && best > -SCORE_MATE_BOUND && depth <= LATE_MOVE_DEPTH &&
            i >= LATE_MOVE_BASE + depth * depth / 2)
            continue;
        // A four that leaves the open-four threat standing only delays matters. At the end of the
        // line, chains of such fours would take most of the time.
        if (extended && i > 0 && best > -SCORE_MATE_BOUND && b.cellClass(us, c) >= C_FOUR &&
            !b.stops(c, b.find(them, C_OPEN_FOUR)))
            continue;
        b.play(c);
        int score;
        if (ply == 0 && refuted_[c]) {
            score = refuted_[c];
        } else if (i == 0) {
            score = -negamax(b, -beta, -alpha, depth - 1, ply + 1);
        } else {
            // Principal variation search: with good ordering the first move is usually best. The
            // others only need to be shown to be no better, using an empty window and, for late
            // quiet moves, less depth. Any that turn out better are searched again, first at full
            // depth and then with the full window.
            int reduction = 0;
            if (depth >= 2 && quiet && i >= 2) {
                reduction = int(0.5 + std::log(depth) * std::log(i + 1) / REDUCTION_DIVISOR) + narrow;
                reduction = std::min(reduction, depth - 1);
            } else if (depth >= 3 && !quiet && !defending && i >= LATE_THREAT) {
                // Most positions offer many pointless threats.
                reduction = 1;
            } else if (depth >= 3 && defending && i >= LATE_DEFENCE) {
                reduction = 1;
            }
            if (ply > 0 && i >= width) reduction = 0;
            score = -negamax(b, -alpha - 1, -alpha, depth - 1 - reduction, ply + 1);
            if (score > alpha && reduction)
                score = -negamax(b, -alpha - 1, -alpha, depth - 1, ply + 1);
            if (score > alpha && score < beta)
                score = -negamax(b, -beta, -alpha, depth - 1, ply + 1);
        }
        b.undo();
        // The score of an interrupted search is worthless: leave without storing anything.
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
            // Good enough: the opponent would avoid this position, so the other moves do not
            // matter. Remember the move, as it is likely to refute sibling positions too.
            if (killers_[ply][0] != c) {
                killers_[ply][1] = killers_[ply][0];
                killers_[ply][0] = c;
            }
            // Results of deep searches count for more. The second term pulls the value back
            // towards zero, so it stays bounded and old experience fades.
            int bonus = std::min(depth * depth, 400) * 16;
            history_[us][c] += bonus - history_[us][c] * (bonus / 16) / 1024;
            break;
        }
    }

    // Step 6: remember the result.
    Bound bound = best >= beta ? LOWER : best > originalAlpha ? EXACT : UPPER;
    entry = {hash, int16_t(toTable(best, ply)), bestMove, int8_t(depth), bound, careful_};
    return best;
}

// Overview:
//   1. Look for a forced win by threats; if there is one, play it.
//   2. Search 1, 2, 3, ... plies deep until the time is up.
//   3. Check each new favourite: if it lets the opponent force a win, exclude it and repeat.
SearchResult Searcher::search(const Board& position, const Limits& limits) {
    limits_ = limits;
    nodes_ = nextClockCheck_ = 0;
    stopped_ = careful_ = false;
    SearchResult result;
    if (position.full()) return result;
    if (position.stones() == 0) {
        // First move of the game: the centre.
        result.move = toCell(position.size() / 2, position.size() / 2);
        return result;
    }

    netState_.setNet(position.size() == 15 && position.rule() == Rule::Freestyle ? net_ : nullptr);
    if (!table_) {
        // calloc, so that untouched pages cost neither time nor memory.
        entryCount_ = std::bit_floor(std::max<size_t>(hashBytes_ / sizeof(Entry), 1024));
        table_.reset(static_cast<Entry*>(std::calloc(entryCount_, sizeof(Entry))));
        if (!table_) throw std::bad_alloc();
    }
    moves_.resize(size_t(MAX_PLY) * MAX_MOVES);
    std::fill_n(refuted_, BOARD_CELLS, 0);
    std::fill_n(&killers_[0][0], 2 * (MAX_PLY + 1), NO_CELL);
    // Experience from the previous move of the game still helps, but should not dominate.
    for (auto& color : history_)
        for (int& h : color) h /= 4;

    auto copy = std::make_unique<Board>(position);  // too large for the stack
    Board& b = *copy;
    Color us = b.sideToMove(), them = ~us;
    // With an immediate win or a single legal defence there is nothing to think about.
    bool forced = b.count(us, C_FIVE) || b.count(them, C_FIVE) || b.count(us, C_OPEN_FOUR);

    // Fallback in case the budget runs out before the first move is searched.
    if (!forced) {
        generate(b, moves_.data(), NO_CELL, 0);
        result.move = moves_[0].cell;
    }

    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Limits::Clock::now() - limits.start)
            .count();
    };
    // Runs the threat solver with 1/16 of the time or nodes. It proves wins, never the absence of
    // one, so running out of budget is harmless.
    auto solveThreats = [&](Board& p) {
        uint64_t budget = limits.maxNodes ? limits.maxNodes / 16 : limits.maxDepth < 64 ? 200000 : UINT64_MAX;
        uint64_t before = solver_.nodes();
        auto deadline = std::min(Limits::Clock::now() + std::chrono::microseconds(limits.softMs * 1000 / 16),
                                 limits.start + std::chrono::milliseconds(limits.hardMs));
        ThreatSolver::Win win = solver_.vct(p, budget, deadline);
        nodes_ += solver_.nodes() - before;
        return win;
    };
    // Moves already checked against forced wins of the opponent.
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
    // int8_t depths in the table limit this to 127.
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
        // A win or loss ends the thinking below, so make sure of it first.
        if (!forced && !careful_ && std::abs(score) >= SCORE_MATE_BOUND) {
            careful_ = true;
            --depth;
            continue;
        }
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
        // Each iteration takes longer than all before it, so another would hardly finish.
        if (elapsed() * 2 >= limits.softMs) break;
        // The search has reached the end of the game.
        if (b.stones() + depth >= b.size() * b.size()) break;
    }
    result.nodes = nodes_;
    result.ms = elapsed();
    return result;
}
