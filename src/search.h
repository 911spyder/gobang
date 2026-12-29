// The search: decides which move to play.
//
// It is an iterative deepening alpha-beta search (principal variation search in negamax form): it
// looks 1 move ahead, then 2, and so on until time runs out. Every iteration makes the next one
// faster, because the best moves found so far are tried first. Around it, the ThreatSolver looks
// for wins that can be forced by threats alone, which go much deeper than a general search can.
//
// Scores are always from the point of view of the side to move. Beyond +-SCORE_MATE_BOUND they
// mean a win or loss that the search has seen; otherwise they are in units of the static
// evaluation (eval.h).
#pragma once
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "eval.h"
#include "net.h"
#include "threats.h"

constexpr int SCORE_MATE = 30000;
constexpr int SCORE_MATE_BOUND = 29000;  // beyond this: a win or loss found by search
// The network is not asked if the static evaluation is further than this from the window.
// Doing without it there wins back most of the speed that the network costs.
constexpr int NET_MARGIN = 3000;
// Hard limit on the length of a line, to bound the recursion.
constexpr int MAX_PLY = 256;

// How long to think. With maxNodes or maxDepth alone, results are reproducible.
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
    // Use this network, or none if null. It should be trained for the board size and rule of the
    // positions to be searched. The caller keeps it alive.
    void setNet(const Net* net) { net_ = net; }
    void clear();  // forget everything, e.g. for a new game or rule
    SearchResult search(const Board& position, const Limits& limits);

    // For learning the order of the moves: a position from inside a search in which some move was
    // good enough to end the search of that position (tools/train_order.py).
    struct Sample {
        struct Tried {
            int own, theirs;  // combinations of patterns, see Board::combo
            int history;      // as the search saw them when it ordered the moves
            int killer;       // 0 no, 1 first, 2 second
            bool refutes;     // is this move good enough, too?
        };
        std::vector<Tried> moves;
        int depth;
        bool defending;  // against an open four being threatened
        bool known;      // did the table have a best move, which goes first anyway?
        int history[2][BOARD_CELLS];
        Cell killers[2];
    };
    // Report such positions now and then. Slows down the search considerably.
    void setSampler(std::function<void(const Sample&)> sampler, uint64_t seed) {
        sampler_ = std::move(sampler);
        sampleRng_.seed(seed);
    }

private:
    // Transposition table entry: what is known about a position that was already searched.
    // Different move orders often lead to the same position, and earlier iterations leave their
    // best move here. New results simply replace old ones in the same slot.
    struct Entry {
        uint64_t key;
        int16_t score;
        Cell move;
        int8_t depth;
        // Whether the score is exact, or only a lower or upper limit; see enum Bound.
        uint8_t bound;
        // Whether a forced win or loss found here is certain, see careful_.
        bool proven;
    };
    static_assert(sizeof(Entry) == 16);
    // A candidate, with its priority: higher is tried earlier.
    struct Move {
        Cell cell;
        int order;
        int value;  // the learned part of it
    };
    struct Free {
        void operator()(void* p) const { std::free(p); }
    };

    // Searches `depth` plies below the current position, which is `ply` moves away from the root.
    // Returns the score if it lies between alpha and beta, and otherwise a limit on that side.
    int negamax(Board& b, int alpha, int beta, int depth, int ply);
    // Fills `moves` with the candidates and returns their number. Only the most promising ones,
    // NODE_WIDTH or at the root ROOT_WIDTH, are in order, best first.
    int generate(const Board& b, Move* moves, Cell ttMove, int ply) const;
    std::unique_ptr<Sample> startSample(int depth, int ply, Cell ttMove) const;
    void finishSample(Sample& sample, Board& b, int beta, int depth, int ply);
    static void sortMoves(Move* first, Move* middle, Move* last);
    // The static evaluation, corrected by the network. The caller only wants to know where the
    // score lies relative to alpha and beta. If the quick evaluation is far outside that window,
    // the correction would hardly change the answer, and is not worth its time.
    int staticScore(const Board& b, int alpha, int beta) {
        int quick = evaluate(b);
        if (!netState_.active() || quick >= beta + NET_MARGIN || quick <= alpha - NET_MARGIN) return quick;
        return netState_.evaluate(b);
    }
    // Has the time or node limit been reached? Checks the clock only now and then.
    bool outOfBudget();

    size_t hashBytes_ = size_t(64) << 20;
    size_t entryCount_ = 0;
    std::unique_ptr<Entry[], Free> table_;
    // How often a move at this cell refuted something, by colour. Improves move ordering.
    int history_[2][BOARD_CELLS] = {};
    // The last two moves that refuted something at this distance from the root.
    Cell killers_[MAX_PLY + 1][2] = {};
    // Room for the candidates of each ply. As local variables they would overflow the stack in long
    // forced lines: threads get 512 KB on macOS, and even the main program only 1 MB on Windows.
    std::vector<Move> moves_;
    Limits limits_;
    // Positions visited, those of the solver included.
    uint64_t nodes_ = 0;
    uint64_t nextClockCheck_ = 0;
    ThreatSolver solver_;
    std::function<void(const Sample&)> sampler_;
    std::mt19937_64 sampleRng_;
    bool sampling_ = false;  // trying the moves of a sample; its nodes do not count
    const Net* net_ = nullptr;
    NetState netState_;
    // Set when the budget is used up. From then on all scores are meaningless and discarded.
    bool stopped_ = false;
    // Normally only the most promising moves are searched, so a position may look lost because its
    // saving move was not among them. Such a score is good enough to compare moves, but not to end
    // the thinking. In careful mode the other moves are tried too before a position counts as lost,
    // and wins and losses in the table that were found without that care are ignored.
    bool careful_ = false;
    int refuted_[BOARD_CELLS] = {};  // scores of root moves proven to lose, else 0
    // Best move and score of the current iteration, usable even when it is interrupted.
    Cell rootMove_ = NO_CELL;
    int rootScore_ = 0;
};
