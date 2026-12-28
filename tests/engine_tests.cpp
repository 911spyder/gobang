#include <cstdio>
#include <memory>
#include <random>
#include <string>

#include "eval.h"
#include "search.h"

static int failures = 0;
#define CHECK(cond) \
    do { if (!(cond)) { ++failures; std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); } } while (0)

// Straightforward referee, independent of the pattern tables.
static bool makesFive(const Board& b, Cell c, Color color, Cell extra = NO_CELL) {
    auto own = [&](int cell) { return cell == extra || b.state(Cell(cell)) == color + 1; };
    for (int d : DIRS) {
        int run = 1;
        for (int p = c + d; own(p); p += d) ++run;
        for (int p = c - d; own(p); p -= d) ++run;
        if (b.rule() == Rule::Standard ? run == 5 : run >= 5) return true;
    }
    return false;
}

static void checkAgainstReferee(const Board& b) {
    int fives[2] = {}, openFours[2] = {};
    for (Cell c : b.cells()) {
        if (!b.empty(c)) continue;
        for (Color color : {BLACK, WHITE}) {
            bool five = makesFive(b, c, color);
            CHECK(five == (b.cellClass(color, c) == C_FIVE));
            if (five) { ++fives[color]; continue; }
            // Fives gained by playing c: count cells on its lines that complete one through c.
            int completions = 0;
            for (int d : DIRS)
                for (int k = -4; k <= 4; ++k) {
                    Cell e = Cell(c + k * d);
                    if (k == 0 || !b.empty(e)) continue;
                    int lo = 0, hi = 0;
                    auto own = [&](int p) { return p == c || p == e || b.state(Cell(p)) == color + 1; };
                    while (own(c + (hi + 1) * d)) ++hi;
                    while (own(c + (lo - 1) * d)) --lo;
                    bool through = k >= lo && k <= hi;
                    int run = hi - lo + 1;
                    completions += through && (b.rule() == Rule::Standard ? run == 5 : run >= 5);
                }
            CellClass k = b.cellClass(color, c);
            CHECK((completions >= 2) == (k == C_OPEN_FOUR));
            CHECK((completions == 1) == (k == C_FOUR || k == C_FOUR_THREE));
            openFours[color] += completions >= 2;
        }
    }
    for (Color color : {BLACK, WHITE}) {
        CHECK(fives[color] == b.count(color, C_FIVE));
        CHECK(openFours[color] == b.count(color, C_OPEN_FOUR));
    }
}

static void checkSame(const Board& a, const Board& b) {
    CHECK(a.hash() == b.hash());
    for (Color color : {BLACK, WHITE}) {
        CHECK(a.evalToMove(color) == b.evalToMove(color));
        CHECK(a.evalWaiting(color) == b.evalWaiting(color));
        for (int k = 0; k < C_COUNT; ++k) CHECK(a.count(color, CellClass(k)) == b.count(color, CellClass(k)));
        for (Cell c : a.cells())
            if (a.empty(c)) {
                CHECK(a.cellClass(color, c) == b.cellClass(color, c));
                CHECK(a.cellValue(color, c) == b.cellValue(color, c));
                CHECK(a.nearStone(c) == b.nearStone(c));
            }
    }
}

static void testIncremental(int size, Rule rule) {
    std::mt19937 rng(size);
    for (int game = 0; game < 20; ++game) {
        Board b(size, rule);
        for (int step = 0; step < 150; ++step) {
            if (b.stones() && rng() % 4 == 0) { b.undo(); continue; }
            Cell c = b.cells()[rng() % b.cells().size()];
            if (b.empty(c)) b.play(c);
        }
        checkAgainstReferee(b);
        // Same stones in another order must give the same state.
        Board fresh(size, rule);
        for (Cell c : b.cells())
            if (!b.empty(c)) fresh.put(c, Color(b.state(c) - 1));
        fresh.setSideToMove(b.sideToMove());
        checkSame(b, fresh);
        while (b.stones()) b.undo();
        checkSame(b, Board(size, rule));
    }
}

// Rows of X (black) and O (white), placed at (0,0) of a 15x15 board.
static Board parse(std::initializer_list<const char*> rows, Color side, Rule rule = Rule::Freestyle) {
    Board b(15, rule);
    int y = 0;
    for (const char* row : rows) {
        for (int x = 0; row[x]; ++x)
            if (row[x] != '.') b.put(toCell(x, y), row[x] == 'X' ? BLACK : WHITE);
        ++y;
    }
    b.setSideToMove(side);
    return b;
}

static SearchResult solve(const Board& b, int depth) {
    Limits limits;
    limits.softMs = limits.hardMs = 1000000;
    limits.maxDepth = depth;
    return Searcher().search(b, limits);
}

static void testRules() {
    for (Rule rule : {Rule::Freestyle, Rule::Standard}) {
        Board six = parse({"XXX.XX"}, BLACK, rule);
        CHECK((six.cellClass(BLACK, toCell(3, 0)) == C_FIVE) == (rule == Rule::Freestyle));
        Board five = parse({"XX.XXO"}, BLACK, rule);
        CHECK(five.cellClass(BLACK, toCell(2, 0)) == C_FIVE);
        Board three = parse({"", "", "....XX"}, BLACK, rule);
        CHECK(three.cellClass(BLACK, toCell(6, 2)) == C_OPEN_THREE);
    }
}

static void testTactics() {
    // Complete five rather than block.
    SearchResult r = solve(parse({"XXXX.", "OOOO."}, BLACK), 4);
    CHECK(r.move == toCell(4, 0) && r.score == SCORE_MATE - 1);
    // Block a four.
    r = solve(parse({"OXXXX.", "..O..O"}, WHITE), 4);
    CHECK(r.move == toCell(5, 0));
    // Turn an open three into an open four.
    r = solve(parse({"", "", "", "....XXX", "...O.O.O"}, BLACK), 4);
    CHECK((r.move == toCell(3, 3) || r.move == toCell(7, 3)) && r.score == SCORE_MATE - 3);
    // An open three must be answered next to it.
    r = solve(parse({"", "", "", "....XXX", "", "....O..O"}, WHITE), 6);
    CHECK(cellY(r.move) == 3 && (cellX(r.move) >= 2 && cellX(r.move) <= 8));
    // Two crossing open twos: black wins with a double three.
    r = solve(parse({"", "", "", "", ".....XX", "....X", "....X", "", "O........O", "O........O"}, BLACK), 8);
    CHECK(r.score >= SCORE_MATE_BOUND);
    // From a lost game: the search claimed a win here, as the opponent's saving move was not among
    // the most promising ones.
    Board b(15, Rule::Freestyle);
    for (auto [x, y] : {std::pair{4, 4}, {5, 4}, {9, 7}, {7, 6}, {7, 9}, {7, 5}, {7, 7}, {8, 7},
                        {6, 5}, {8, 8}, {8, 9}, {6, 6}, {5, 7}, {8, 5}, {8, 6}, {9, 4}})
        b.play(toCell(x, y));
    CHECK(solve(b, 8).score < SCORE_MATE_BOUND);
}

// Plays out claimed wins: every first reply must leave a win, and so must every
// position of a playout in which the defender mixes sensible and random moves.
static void testSolverProofs(Rule rule) {
    using Clock = ThreatSolver::Clock;
    std::mt19937 rng(7);
    ThreatSolver solver;
    int wins[2] = {};
    for (int trial = 0; trial < 400; ++trial) {
        Board b(15, rule);
        for (int stones = 0; stones < (trial % 2 ? 14 : 28);) {
            Cell c = toCell(3 + int(rng() % 9), 3 + int(rng() % 9));
            if (b.empty(c)) b.play(c), ++stones;
        }
        for (bool threes : {false, true}) {
            solver.clear();
            auto solve = [&](Board& p) {
                return threes ? solver.vct(p, 200000, Clock::time_point::max()) : solver.vcf(p, 200000);
            };
            Color us = b.sideToMove();
            ThreatSolver::Win win = solve(b);
            if (!win || win.plies < 5) continue;
            ++wins[threes];
            Board after = b;
            after.play(win.move);
            for (Cell reply : b.cells()) {
                if (!after.empty(reply)) continue;
                CHECK(!after.count(~us, C_FIVE));
                after.play(reply);
                CHECK(solve(after));
                after.undo();
            }
            Board game = b;
            bool won = false;
            for (int turn = 0; turn < 40 && !won; ++turn) {
                ThreatSolver::Win next = solve(game);
                CHECK(next);
                if (!next) break;
                won = makesFive(game, next.move, us);
                game.play(next.move);
                if (won) break;
                Cell reply = NO_CELL;
                if (game.count(us, C_FIVE)) {
                    reply = game.find(us, C_FIVE);
                } else {
                    std::vector<Cell> replies;
                    if (game.count(us, C_OPEN_FOUR)) game.forEachDefence([&](Cell c) { replies.push_back(c); });
                    if (replies.empty())
                        for (Cell c : game.cells()) if (game.empty(c)) replies.push_back(c);
                    reply = replies[rng() % replies.size()];
                }
                CHECK(!makesFive(game, reply, ~us));
                game.play(reply);
            }
            CHECK(won);
        }
    }
    std::printf("solver proofs checked: %d by fours, %d by threats\n", wins[0], wins[1]);
    CHECK(wins[0] >= 10 && wins[1] >= 30);
}

// forEachDefence() must leave out exactly the moves that lose to an open four already threatened.
static void testDefences(Rule rule) {
    std::mt19937 rng(11);
    int positions = 0, none = 0;
    for (int trial = 0; trial < 60000; ++trial) {
        Board b(15, rule);
        for (int stones = 0; stones < 8 + trial % 16;) {
            Cell c = toCell(int(rng() % 8), int(rng() % 8));
            if (b.empty(c)) b.play(c), ++stones;
        }
        Color us = b.sideToMove(), them = ~us;
        if (b.count(us, C_FIVE) || b.count(them, C_FIVE) || !b.count(them, C_OPEN_FOUR)) continue;
        std::vector<Cell> threats, visited, expected;
        for (Cell c : b.cells())
            if (b.empty(c) && b.cellClass(them, c) == C_OPEN_FOUR) threats.push_back(c);
        b.forEachDefence([&](Cell c) { visited.push_back(c); });
        for (Cell c : b.cells()) {
            if (!b.empty(c)) continue;
            bool four = b.cellClass(us, c) >= C_FOUR, stopped = true;
            b.play(c);
            for (Cell t : threats) stopped &= !b.empty(t) || b.cellClass(them, t) != C_OPEN_FOUR;
            b.undo();
            if (four || stopped) expected.push_back(c);
        }
        CHECK(visited == expected);
        ++positions;
        none += expected.empty();
    }
    std::printf("defences checked in %d positions, %d of them without any\n", positions, none);
    CHECK(positions > 1000 && none > 10);
}

static void testLimits() {
    Board b = parse({"", "", "", "....X.O", ".....XO"}, BLACK);
    Searcher s;
    Limits limits;
    limits.softMs = limits.hardMs = 200;
    SearchResult r = s.search(b, limits);
    CHECK(r.move != NO_CELL && r.ms >= 50 && r.ms < 260);
    limits.start = Limits::Clock::now();
    limits.softMs = limits.hardMs = 0;
    r = s.search(b, limits);
    CHECK(r.move != NO_CELL && b.empty(r.move));
    limits.softMs = limits.hardMs = 1000000;
    limits.maxNodes = 5000;
    CHECK(Searcher().search(b, limits).move == Searcher().search(b, limits).move);
}

// Without arguments runs everything; otherwise only the named part.
// The network's running totals must not depend on how a position was reached.
static void testNet() {
    std::mt19937 rng(5);
    auto net = std::make_unique<Net>();
    auto number = [&] { return float(int(rng() % 2001) - 1000) / 1000; };
    std::vector<uint8_t> halves;
    int count = 1 << KEY_BITS / 2;
    for (int i = 0; i < count; ++i)
        for (int k = 0; k < LINE_REACH; ++k) halves.push_back(uint8_t(i >> 2 * k & 3));
    net->numberHalves(halves);
    net->table.resize(size_t(count * (count + 1) / 2));
    for (auto& row : net->table) for (int16_t& x : row.v) x = int16_t(300 * number());
    for (auto& w : net->weight0) for (float& x : w) x = number() / 500;
    for (float& x : net->bias0) x = number();
    for (auto& w : net->weight1) for (float& x : w) x = number() / 4;
    for (auto& w : net->weight2) for (float& x : w) x = number() / 4;
    for (float& x : net->weight3) x = number() / 4;
    for (float& x : net->bias1) x = number();
    for (float& x : net->bias2) x = number();
    net->bias3 = 0;
    auto running = std::make_unique<NetState>(), fresh = std::make_unique<NetState>();
    running->setNet(net.get());
    int different = 0;
    for (int size : {15, 20}) {
        Board b(size, Rule::Freestyle);
        for (int step = 0; step < 600; ++step) {
            for (int n = int(rng() % 4); n && b.stones(); --n) b.undo();
            for (int n = int(rng() % 5); n && b.stones() < 90; --n) {
                Cell c = b.cells()[rng() % b.cells().size()];
                if (b.empty(c)) b.play(c);
            }
            fresh->setNet(net.get());
            int score = running->evaluate(b);
            CHECK(score == fresh->evaluate(b));
            different += score != evaluate(b);
        }
    }
    CHECK(different > 1000);
}

int main(int argc, char** argv) {
    std::string part = argc > 1 ? argv[1] : "";
    if (part.empty() || part == "proofs-freestyle") testSolverProofs(Rule::Freestyle);
    if (part.empty() || part == "proofs-standard") testSolverProofs(Rule::Standard);
    if (part.empty() || part == "basic") {
        for (int size : {5, 15, 20})
            for (Rule rule : {Rule::Freestyle, Rule::Standard}) testIncremental(size, rule);
        testRules();
        for (Rule rule : {Rule::Freestyle, Rule::Standard}) testDefences(rule);
        testTactics();
        testLimits();
        testNet();
    }
    std::printf(failures ? "%d checks failed\n" : "all engine tests passed\n", failures);
    return failures != 0;
}
