#include "search.h"

#include <algorithm>
#include <bit>
#include <new>

namespace {

enum Bound : uint8_t { NONE, UPPER, LOWER, EXACT };
constexpr int INF = 32000;
constexpr int MAX_MOVES = MAX_SIZE * MAX_SIZE;
constexpr int ROOT_WIDTH = 60;
constexpr int NODE_WIDTH = 30;

int evaluate(const Board& b) {
    Color us = b.sideToMove(), them = ~us;
    // Having the move is worth a share of one's own potential.
    int score = b.value(us) * 5 / 4 - b.value(them) + 20;
    if (b.count(us, C_FOUR_THREE)) score += 300;
    else if (b.count(us, C_DOUBLE_THREE)) score += 100;
    if (b.count(them, C_OPEN_FOUR)) score -= 150;
    return std::clamp(score, -20000, 20000);
}

// Mate scores are stored relative to the node, not the root.
int toTable(int s, int ply) { return s >= SCORE_MATE_BOUND ? s + ply : s <= -SCORE_MATE_BOUND ? s - ply : s; }
int fromTable(int s, int ply) { return s >= SCORE_MATE_BOUND ? s - ply : s <= -SCORE_MATE_BOUND ? s + ply : s; }

Cell findClass(const Board& b, Color c, CellClass k) {
    for (Cell cell : b.cells())
        if (b.empty(cell) && b.cellClass(c, cell) == k) return cell;
    return NO_CELL;
}

}  // namespace

void Searcher::setHashBytes(size_t bytes) {
    if (bytes == hashBytes_) return;
    hashBytes_ = bytes;
    table_.reset();
}

void Searcher::clear() {
    table_.reset();
    std::fill_n(&history_[0][0], 2 * BOARD_CELLS, 0);
}

bool Searcher::outOfBudget() {
    if (stopped_) return true;
    if (limits_.maxNodes && nodes_ >= limits_.maxNodes) return stopped_ = true;
    if ((nodes_ & 255) == 0 &&
        Limits::Clock::now() - limits_.start >= std::chrono::milliseconds(limits_.hardMs))
        stopped_ = true;
    return stopped_;
}

// Precondition: neither side can complete five right now, and the side to move
// has no open four. Returns moves in descending order of promise.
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
        moves[n++] = {c, order};
    };

    if (b.count(them, C_OPEN_FOUR)) {
        // We must play a four, or change what one of their winning cells sees:
        // anything else leaves that cell winning. This excludes no valid defence.
        Cell threat = findClass(b, them, C_OPEN_FOUR);
        for (Cell c : b.cells()) {
            if (!b.empty(c)) continue;
            int dx = std::abs(cellX(c) - cellX(threat)), dy = std::abs(cellY(c) - cellY(threat));
            bool sees = std::max(dx, dy) <= LINE_REACH && (dx == 0 || dy == 0 || dx == dy);
            if (sees || b.cellClass(us, c) >= C_FOUR) add(c);
        }
    } else {
        for (Cell c : b.cells())
            if (b.empty(c) && (b.nearStone(c) || c == ttMove)) add(c);
        if (n == 0)
            for (Cell c : b.cells())
                if (b.empty(c)) add(c);
    }

    int width = std::min(n, ply == 0 ? ROOT_WIDTH : NODE_WIDTH);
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
        if (ply == 0) rootMove_ = findClass(b, us, C_FIVE);
        return SCORE_MATE - ply - 1;
    }
    if (ply >= MAX_PLY) return evaluate(b);
    if (b.count(them, C_FIVE)) {
        // Only one reply can hold; it costs no depth.
        Cell block = findClass(b, them, C_FIVE);
        if (ply == 0) rootMove_ = block;
        if (b.count(them, C_FIVE) > 1) return -(SCORE_MATE - ply - 2);
        b.play(block);
        int score = -negamax(b, -beta, -alpha, depth, ply + 1);
        b.undo();
        return score;
    }
    if (b.count(us, C_OPEN_FOUR)) {
        if (ply == 0) rootMove_ = findClass(b, us, C_OPEN_FOUR);
        return SCORE_MATE - ply - 3;
    }
    if (depth <= 0) return evaluate(b);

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

    Move moves[MAX_MOVES];
    int n = generate(b, moves, ttMove, ply);
    bool defending = b.count(them, C_OPEN_FOUR) > 0;
    int best = -INF, originalAlpha = alpha;
    Cell bestMove = NO_CELL;

    for (int i = 0; i < n; ++i) {
        Cell c = moves[i].cell;
        bool quiet = !defending && b.cellClass(us, c) < C_OPEN_THREE &&
                     b.cellClass(them, c) < C_OPEN_THREE;
        b.play(c);
        int score;
        if (i == 0) {
            score = -negamax(b, -beta, -alpha, depth - 1, ply + 1);
        } else {
            int reduction = 0;
            if (depth >= 3 && quiet && i >= 4) reduction = 1 + (i >= 12) + (depth >= 7);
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
    nodes_ = 0;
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
        if (std::abs(score) >= SCORE_MATE_BOUND) break;
        if (elapsed() * 2 >= limits.softMs) break;
        if (b.stones() + depth >= b.size() * b.size()) break;
    }
    result.nodes = nodes_;
    result.ms = elapsed();
    return result;
}
