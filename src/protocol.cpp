#include "protocol.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <istream>
#include <ostream>
#include <sstream>
#include <vector>

namespace {

// Size of the transposition table for the memory limit in bytes (0: no limit).
size_t hashBytesFor(int64_t maxMemory) {
    constexpr int64_t MB = 1 << 20;
    if (maxMemory <= 0) return size_t(256 * MB);
    // Leave room for the tables, the runtime and the search stack.
    return size_t(std::clamp((maxMemory - 30 * MB) / 2, 1 * MB, 256 * MB));
}

}  // namespace

// std::endl flushes; a reply left in the buffer would cost us the game.
void Protocol::reply(const std::string& text) { out_ << text << std::endl; }

void Protocol::run() {
    std::string line;
    while (std::getline(in_, line)) {
        received_ = Limits::Clock::now();
        // Managers on Windows end lines with CR LF.
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        if (!line.empty() && !handle(line)) break;
    }
}

bool Protocol::handle(const std::string& line) {
    std::istringstream words(line);
    std::string command, args;
    words >> command;
    std::getline(words >> std::ws, args);
    for (char& c : command) c = char(std::toupper(static_cast<unsigned char>(c)));

    if (command == "END") return false;
    if (command == "ABOUT") {
        reply("name=\"Gobang\", version=\"0.7.1\"");
    } else if (command == "START") {
        int size = 0;
        std::istringstream(args) >> size;
        if (size < MIN_SIZE || size > MAX_SIZE) reply("ERROR unsupported board size");
        else start(size), reply("OK");
    } else if (command == "RECTSTART") {
        reply("ERROR rectangular boards are not supported");
    } else if (command == "INFO") {
        info(args);
    } else if (command != "RESTART" && command != "BEGIN" && command != "TURN" &&
               command != "BOARD" && command != "TAKEBACK") {
        reply("UNKNOWN command");
    } else if (!board_) {
        reply("ERROR no game started");
    } else if (command == "RESTART") {
        start(board_->size());
        reply("OK");
    } else if (command == "BEGIN") {
        if (board_->stones()) reply("ERROR the board is not empty");
        else think();
    } else if (command == "TURN") {
        Cell c;
        if (!parseMove(args, c) || !board_->empty(c)) reply("ERROR illegal move");
        else board_->play(c), think();
    } else if (command == "BOARD") {
        readBoard();
    } else {  // TAKEBACK
        Cell c;
        if (!parseMove(args, c) || board_->lastMove() != c) reply("ERROR not the last move");
        else board_->undo(), reply("OK");
    }
    return true;
}

void Protocol::start(int size) {
    board_ = std::make_unique<Board>(size, rule_);
    searcher_.clear();
    if (chooseNet_) chooseNet();
}

bool Protocol::setNet(const std::filesystem::path& file) {
    net_ = std::make_unique<Net>();
    if (!net_->load(file)) net_.reset();
    netName_ = file.stem().string();
    searcher_.setNet(net_.get());
    return net_ != nullptr;
}

// A network helps only on boards like those it was trained on: the one for 15x15 loses 100 Elo on
// 20x20. Without a suitable file we play with the static evaluation alone.
void Protocol::chooseNet() {
    std::string name = (rule_ == Rule::Freestyle ? "freestyle" : "standard") + std::to_string(board_->size());
    if (name != netName_) setNet(netFolder_ / (name + ".bin"));
}

void Protocol::setRule(Rule rule) {
    if (rule == rule_) return;
    rule_ = rule;
    if (!board_) return;
    Board old = *board_;
    start(old.size());
    for (Cell c : old.cells())
        if (!old.empty(c)) board_->put(c, Color(old.state(c) - 1));
    board_->setSideToMove(old.sideToMove());
}

void Protocol::info(const std::string& args) {
    std::istringstream words(args);
    std::string key;
    int64_t value;
    if (!(words >> key >> value)) return;  // unknown or non-numeric: ignore, as specified
    for (char& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));

    if (key == "timeout_turn") turnMs_ = value;
    else if (key == "timeout_match") matchMs_ = value;
    else if (key == "time_left") leftMs_ = value;
    else if (key == "max_memory") searcher_.setHashBytes(hashBytesFor(value));
    else if (key == "rule") {
        if (value & (4 | 8)) reply("MESSAGE renju and caro are not supported yet");
        setRule(value & 1 ? Rule::Standard : Rule::Freestyle);
    }
    // Not part of Gomocup: reproducible limits for testing.
    else if (key == "max_node") maxNodes_ = uint64_t(std::max<int64_t>(value, 0));
    else if (key == "max_depth") maxDepth_ = int(std::clamp<int64_t>(value, 1, 64));
}

bool Protocol::parseMove(const std::string& text, Cell& cell) const {
    int x, y;
    char comma;
    std::istringstream words(text);
    if (!(words >> x >> comma >> y) || comma != ',' || !board_->onBoard(x, y)) return false;
    cell = toCell(x, y);
    return true;
}

void Protocol::readBoard() {
    std::vector<Cell> own, theirs;
    std::string line;
    bool valid = true;
    Board fresh(board_->size(), rule_);
    while (std::getline(in_, line)) {
        std::istringstream words(line);
        std::string first;
        words >> first;
        if (first == "DONE" || first == "done") break;
        int x, y, who;
        char c1, c2;
        std::istringstream fields(line);
        if (!(fields >> x >> c1 >> y >> c2 >> who) || !fresh.onBoard(x, y) || who < 1 || who > 2) {
            valid = false;
            continue;
        }
        (who == 1 ? own : theirs).push_back(toCell(x, y));
    }
    received_ = Limits::Clock::now();
    // It is our turn, so with equal counts we are the side that started.
    Color us = own.size() == theirs.size() ? BLACK : WHITE;
    auto place = [&](const std::vector<Cell>& cells, Color color) {
        for (Cell c : cells) {
            if (fresh.empty(c)) fresh.put(c, color);
            else valid = false;
        }
    };
    // Interleave so that TAKEBACK of the last move works.
    for (size_t i = 0; i < std::max(own.size(), theirs.size()); ++i) {
        if (us == BLACK && i < own.size()) place({own[i]}, us);
        if (i < theirs.size()) place({theirs[i]}, ~us);
        if (us == WHITE && i < own.size()) place({own[i]}, us);
    }
    if (!valid) return reply("ERROR invalid board");
    fresh.setSideToMove(us);
    *board_ = fresh;
    think();
}

Limits Protocol::makeLimits() const {
    Limits limits;
    limits.start = received_;
    limits.maxNodes = maxNodes_;
    limits.maxDepth = maxDepth_;
    // Reserve for pipes and process scheduling, which count against us.
    auto reserve = [](int64_t ms) { return std::max<int64_t>(ms - std::max<int64_t>(30, ms / 25), 1); };
    int64_t turn = reserve(turnMs_);
    limits.softMs = limits.hardMs = turn;
    if (matchMs_ > 0) {
        int64_t left = reserve(std::min(leftMs_, matchMs_));
        // Plan as if about 12 moves were still to come. Games are short, and time saved early is
        // often never used. The hard limit allows for one difficult move.
        limits.softMs = std::min(turn, left / 12);
        limits.hardMs = std::min(turn, left / 5);
    }
    return limits;
}

void Protocol::think() {
    if (board_->full()) return reply("ERROR the board is full");
    SearchResult r = searcher_.search(*board_, makeLimits());
    char text[160];
    std::snprintf(text, sizeof text, "MESSAGE depth %d score %d nodes %llu ms %lld net %s", r.depth, r.score,
                  static_cast<unsigned long long>(r.nodes), static_cast<long long>(r.ms),
                  net_ ? netName_.substr(0, 40).c_str() : "none");
    reply(text);
    board_->play(r.move);
    reply(std::to_string(cellX(r.move)) + "," + std::to_string(cellY(r.move)));
}
