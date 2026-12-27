// Learns the evaluation weights from self-play.
//
//   tuner generate freestyle|standard SIZE SECONDS THREADS NODES SEED [OPENINGS] >> games.txt
//   tuner fit freestyle|standard THREADS OUTPUT.inc games.txt...
//
// OPENINGS is a file as printed by tools/make_openings.py. Balanced openings matter here too:
// random ones are mostly decided from the start, and teach little about positions that are not.
//
// Game lines: rule size opening-length result(1, 0.5 or 0 for the first player) x,y ...
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "eval.h"
#include "search.h"

namespace {

using Clock = std::chrono::steady_clock;

bool parseRule(const std::string& name, Rule& rule) {
    rule = name == "standard" ? Rule::Standard : Rule::Freestyle;
    return name == "standard" || name == "freestyle";
}

template <class Work>
void parallel(int threads, Work work) {
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back(work, t);
    for (auto& t : pool) t.join();
}

// ---------------------------------------------------------------- generate

// Stones scattered near the centre; false if the position is already tactical.
bool randomOpening(Board& b, std::mt19937_64& rng) {
    int plies = 2 + int(rng() % 11), reach = plies < 6 ? 2 : 3, mid = b.size() / 2;
    while (b.stones() < plies) {
        Cell c = toCell(mid - reach + int(rng() % (2 * reach + 1)), mid - reach + int(rng() % (2 * reach + 1)));
        if (b.empty(c)) b.play(c);
    }
    for (Color color : {BLACK, WHITE})
        if (b.count(color, C_FIVE) || b.count(color, C_OPEN_FOUR)) return false;
    return true;
}

// One opening per line, as "x,y x,y ...".
std::vector<std::vector<Cell>> readOpenings(const std::string& file, int size) {
    std::vector<std::vector<Cell>> result;
    std::ifstream in(file);
    std::string line, move;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::vector<Cell> cells;
        int x, y;
        while (words >> move)
            if (std::sscanf(move.c_str(), "%d,%d", &x, &y) == 2 && x >= 0 && y >= 0 && x < size && y < size)
                cells.push_back(toCell(x, y));
        if (!cells.empty()) result.push_back(cells);
    }
    return result;
}

int generate(const std::string& ruleName, int size, double seconds, int threads, uint64_t nodes, uint64_t seed,
             const std::string& openingsFile) {
    Rule rule;
    if (!parseRule(ruleName, rule) || size < 9 || size > MAX_SIZE) return 2;
    std::vector<std::vector<Cell>> openings;
    if (!openingsFile.empty()) {
        openings = readOpenings(openingsFile, size);
        if (openings.empty()) return std::fprintf(stderr, "no openings in %s\n", openingsFile.c_str()), 1;
    }
    std::mutex mutex;
    auto deadline = Clock::now() + std::chrono::duration<double>(seconds);
    parallel(threads, [&](int id) {
        std::mt19937_64 rng(seed * 1000 + uint64_t(id));
        Searcher searcher;
        searcher.setHashBytes(size_t(4) << 20);
        while (Clock::now() < deadline) {
            Board b(size, rule);
            if (openings.empty()) {
                if (!randomOpening(b, rng)) continue;
            } else {
                for (Cell c : openings[rng() % openings.size()]) b.play(c);
            }
            std::vector<Cell> moves;
            Board opening = b;
            int openingLength = b.stones();
            while (opening.stones()) moves.insert(moves.begin(), opening.lastMove()), opening.undo();
            searcher.clear();
            double result = 0.5;
            while (!b.full()) {
                Limits limits;
                limits.softMs = limits.hardMs = 1000000;
                // Varied, so that games from the same opening differ.
                limits.maxNodes = nodes / 2 + rng() % (nodes + 1);
                SearchResult r = searcher.search(b, limits);
                if (r.score >= SCORE_MATE_BOUND) {  // wins are proven, so stop here
                    result = b.sideToMove() == BLACK;
                    break;
                }
                b.play(r.move);
                moves.push_back(r.move);
            }
            std::ostringstream line;
            line << ruleName << ' ' << size << ' ' << openingLength << ' ' << result;
            for (Cell c : moves) line << ' ' << cellX(c) << ',' << cellY(c);
            std::lock_guard lock(mutex);
            std::cout << line.str() << '\n';
        }
    });
    return 0;
}

// --------------------------------------------------------------------- fit

// The weight of a combination is the sum of its four patterns' weights plus a
// correction, which is regularised so that rare combinations stay near the sum.
constexpr int LINE_PARAMS = 2 * PATTERN_COUNT;
constexpr int COMBO_PARAMS = 2 * COMBO_COUNT;
constexpr int PRESENCE_PARAMS = 2 * PRESENCE_COUNT;
constexpr int PARAMS = LINE_PARAMS + COMBO_PARAMS + PRESENCE_PARAMS + 1;

struct Feature {
    uint16_t param;
    int16_t count;
};
struct Sample {
    size_t begin, end;
    float target;    // result for the side to move
    float baseline;  // score by the current evaluation
};
struct Dataset {
    std::vector<Feature> features;
    std::vector<Sample> samples;
};

std::vector<std::array<int, 4>> comboPatterns() {
    std::vector<std::array<int, 4>> result;
    for (int a = 0; a < PATTERN_COUNT; ++a)
        for (int b = a; b < PATTERN_COUNT; ++b)
            for (int c = b; c < PATTERN_COUNT; ++c)
                for (int d = c; d < PATTERN_COUNT; ++d) result.push_back({a, b, c, d});
    return result;
}

void addSample(Dataset& data, const Board& b, double target) {
    static const auto patterns = comboPatterns();
    std::vector<int> count(PARAMS);
    for (int side : {0, 1}) {
        Color color = side ? ~b.sideToMove() : b.sideToMove();
        for (Cell c : b.cells()) {
            if (!b.empty(c)) continue;
            int combo = b.combo(color, c);
            ++count[LINE_PARAMS + side * COMBO_COUNT + combo];
            for (int p : patterns[combo]) ++count[side * PATTERN_COUNT + p];
        }
        for (int i = 0; i < PRESENCE_COUNT; ++i)
            count[LINE_PARAMS + COMBO_PARAMS + side * PRESENCE_COUNT + i] = b.count(color, PRESENCE[i]) > 0;
    }
    count[PARAMS - 1] = 1;
    // Combination 0 and pattern 0 mean "nothing here"; they stay at zero.
    for (int side : {0, 1}) count[side * PATTERN_COUNT] = count[LINE_PARAMS + side * COMBO_COUNT] = 0;
    size_t begin = data.features.size();
    for (int i = 0; i < PARAMS; ++i)
        if (count[i]) data.features.push_back({uint16_t(i), int16_t(count[i])});
    data.samples.push_back({begin, data.features.size(), float(target), float(evaluate(b))});
}

double sigmoid(double x) { return 1 / (1 + std::exp(-x)); }
double logLoss(double p, double target) {
    p = std::clamp(p, 1e-7, 1 - 1e-7);
    return -(target * std::log(p) + (1 - target) * std::log(1 - p));
}

double predict(const Dataset& data, const Sample& s, const std::vector<double>& w) {
    double x = 0;
    for (size_t i = s.begin; i < s.end; ++i) x += w[data.features[i].param] * data.features[i].count;
    return x;
}

double loss(const Dataset& data, const std::vector<double>& w) {
    double sum = 0;
    for (const Sample& s : data.samples) sum += logLoss(sigmoid(predict(data, s, w)), s.target);
    return sum / double(data.samples.size());
}

// The current evaluation, given the scale that suits it best.
double baselineLoss(const Dataset& data) {
    double best = 1e9;
    for (double scale = 25; scale < 3000; scale *= 1.1) {
        double sum = 0;
        for (const Sample& s : data.samples) sum += logLoss(sigmoid(s.baseline / scale), s.target);
        best = std::min(best, sum / double(data.samples.size()));
    }
    return best;
}

int fit(const std::string& ruleName, int threads, const std::string& output, const std::vector<std::string>& files) {
    Rule rule;
    if (!parseRule(ruleName, rule)) return 2;
    Dataset train, held;
    size_t games = 0;
    std::hash<std::string> hash;
    for (const auto& file : files) {
        std::ifstream in(file);
        if (!in) return std::fprintf(stderr, "cannot read %s\n", file.c_str()), 1;
        std::string line, name, move;
        while (std::getline(in, line)) {
            std::istringstream words(line);
            int size, opening;
            double result;
            if (!(words >> name >> size >> opening >> result) || name != ruleName) continue;
            ++games;
            // Split by opening: games that share one also share positions, and those must not end
            // up on both sides.
            std::string key;
            auto movesStart = words.tellg();
            for (int i = 0; i < opening && words >> move; ++i) key += move + ' ';
            words.clear();
            words.seekg(movesStart);
            Dataset& data = hash(key) % 10 == 0 ? held : train;
            Board b(size, rule);
            while (true) {
                Color us = b.sideToMove();
                // Only positions of the kind the search evaluates statically.
                bool quiet = !b.count(us, C_FIVE) && !b.count(~us, C_FIVE) && !b.count(us, C_OPEN_FOUR) &&
                             !b.count(~us, C_OPEN_FOUR);
                if (b.stones() >= opening && quiet) addSample(data, b, us == BLACK ? result : 1 - result);
                if (!(words >> move)) break;
                int x, y;
                if (std::sscanf(move.c_str(), "%d,%d", &x, &y) != 2) break;
                b.play(toCell(x, y));
            }
        }
    }
    if (train.samples.empty() || held.samples.empty()) return std::fprintf(stderr, "no data\n"), 1;
    std::printf("%zu games, %zu training and %zu held-out positions\n", games, train.samples.size(), held.samples.size());

    // Bring all inputs to a similar size, so that one learning rate suits them.
    std::vector<double> norm(PARAMS);
    for (const Feature& f : train.features) norm[f.param] += double(f.count) * f.count;
    for (double& x : norm) x = std::max(std::sqrt(x / double(train.samples.size())), 0.02);

    // Full-batch Adam on u = w * norm.
    std::vector<double> w(PARAMS), m(PARAMS), v(PARAMS), best;
    double bestLoss = 1e9, n = double(train.samples.size());
    for (int step = 1; step <= 1500; ++step) {
        std::vector<std::vector<double>> gradients(threads, std::vector<double>(PARAMS));
        parallel(threads, [&](int id) {
            auto& g = gradients[id];
            for (size_t i = id; i < train.samples.size(); i += threads) {
                const Sample& s = train.samples[i];
                double error = (sigmoid(predict(train, s, w)) - s.target) / n;
                for (size_t k = s.begin; k < s.end; ++k) g[train.features[k].param] += error * train.features[k].count;
            }
        });
        double rate = step < 800 ? 0.01 : step < 1200 ? 0.003 : 0.001;
        for (int i = 0; i < PARAMS; ++i) {
            double g = 0;
            for (auto& part : gradients) g += part[i];
            bool correction = i >= LINE_PARAMS && i < LINE_PARAMS + COMBO_PARAMS;
            g = (g + (correction ? 3e-4 : 1e-6) * w[i]) / norm[i];
            m[i] = 0.9 * m[i] + 0.1 * g;
            v[i] = 0.999 * v[i] + 0.001 * g * g;
            w[i] -= rate / norm[i] * (m[i] / (1 - std::pow(0.9, step))) / (std::sqrt(v[i] / (1 - std::pow(0.999, step))) + 1e-9);
        }
        if (step % 50 == 0) {
            double l = loss(held, w);
            if (l < bestLoss) bestLoss = l, best = w;
            if (step % 500 == 0) std::printf("step %d: training %.4f, held-out %.4f\n", step, loss(train, w), l);
        }
    }
    const auto patterns = comboPatterns();
    for (int side : {0, 1})  // what the engine will use
        for (int i = 0; i < COMBO_COUNT; ++i) {
            double& x = best[LINE_PARAMS + side * COMBO_COUNT + i];
            double sum = x;
            for (int p : patterns[i]) sum += best[side * PATTERN_COUNT + p];
            x += std::round(sum * EVAL_SCALE) / EVAL_SCALE - sum;
        }
    bestLoss = loss(held, best);
    std::printf("held-out log loss: current evaluation %.4f, tuned (rounded) %.4f\n", baselineLoss(held), bestLoss);

    auto rounded = [](double x) { return int(std::lround(std::clamp(x * EVAL_SCALE, -30000.0, 30000.0))); };
    std::ofstream out(output);
    out << "{{";
    for (int side : {0, 1}) {
        out << (side ? ",\n  {" : "{");
        for (int i = 0; i < COMBO_COUNT; ++i) {
            double x = best[LINE_PARAMS + side * COMBO_COUNT + i];
            for (int p : patterns[i]) x += best[side * PATTERN_COUNT + p];
            out << (i == 0 ? "" : i % 20 ? ", " : ",\n   ") << rounded(x);
        }
        out << "}";
    }
    out << "},\n {";
    for (int side : {0, 1}) {
        out << (side ? ", {" : "{");
        for (int i = 0; i < PRESENCE_COUNT; ++i)
            out << (i ? ", " : "") << rounded(best[LINE_PARAMS + COMBO_PARAMS + side * PRESENCE_COUNT + i]);
        out << "}";
    }
    out << "},\n " << rounded(best[PARAMS - 1]) << "}\n";

    static const char* NAMES[] = {"none", "one", "two", "open two", "three", "open three", "four", "open four", "five"};
    for (int p = 1; p < PATTERN_COUNT; ++p)
        std::printf("%-11s to move %6d   waiting %6d\n", NAMES[p], rounded(best[p]), rounded(best[PATTERN_COUNT + p]));
    return out ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    if ((a.size() == 7 || a.size() == 8) && a[0] == "generate")
        return generate(a[1], std::stoi(a[2]), std::stod(a[3]), std::stoi(a[4]), std::stoull(a[5]), std::stoull(a[6]),
                        a.size() == 8 ? a[7] : "");
    if (a.size() >= 5 && a[0] == "fit") return fit(a[1], std::stoi(a[2]), a[3], {a.begin() + 4, a.end()});
    std::fprintf(stderr, "usage: see the top of tools/tuner.cpp\n");
    return 2;
}
