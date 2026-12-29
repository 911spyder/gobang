// The Gomocup protocol: line-based commands on standard input, replies on standard output.
//
//   START 15      -> OK            new game on a 15x15 board
//   BEGIN         -> 7,7           we play first
//   TURN 7,8      -> 8,8           the opponent played 7,8; our reply
//   BOARD ... DONE -> 9,9          set up a position, given as x,y,who (1 own, 2 opponent)
//   INFO key value                 time, memory and rule settings; never answered
//   END                            quit
//
// Lines starting with MESSAGE are comments, shown in the manager's log.
#pragma once
#include <filesystem>
#include <iosfwd>
#include <memory>
#include <string>

#include "search.h"

// Gomocup (Piskvork) text protocol.
class Protocol {
public:
    Protocol(std::istream& in, std::ostream& out) : in_(in), out_(out) {}
    void run();
    // Use this network file for every board; false if it cannot be loaded.
    bool setNet(const std::filesystem::path& file);
    // Look here for a network trained for the board of each game, such as freestyle15.bin.
    void setNetFolder(const std::filesystem::path& folder) { netFolder_ = folder, chooseNet_ = true; }

private:
    bool handle(const std::string& line);  // false: quit
    void start(int size);
    void info(const std::string& args);
    void readBoard();
    void chooseNet();
    // The rule may arrive after START, so the board is rebuilt if necessary.
    void setRule(Rule rule);
    // Searches, plays the move on our board and prints it.
    void think();
    Limits makeLimits() const;
    bool parseMove(const std::string& text, Cell& cell) const;
    void reply(const std::string& text);

    std::istream& in_;
    std::ostream& out_;
    std::unique_ptr<Board> board_;
    Searcher searcher_;
    std::filesystem::path netFolder_;
    bool chooseNet_ = false;  // by board and rule, from netFolder_
    std::unique_ptr<Net> net_;
    std::string netName_;  // of the network last looked for or given
    Rule rule_ = Rule::Freestyle;
    // When the current command arrived. Our time runs from here.
    Limits::Clock::time_point received_;
    // Settings from INFO, with the defaults of the protocol. matchMs_ = 0: no limit per game.
    int64_t turnMs_ = 30000;
    int64_t matchMs_ = 0;
    int64_t leftMs_ = INT32_MAX;
    uint64_t maxNodes_ = 0;
    int maxDepth_ = 64;
};
