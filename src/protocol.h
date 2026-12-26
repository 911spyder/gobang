#pragma once
#include <iosfwd>
#include <memory>
#include <string>

#include "search.h"

// Gomocup (Piskvork) text protocol.
class Protocol {
public:
    Protocol(std::istream& in, std::ostream& out) : in_(in), out_(out) {}
    void run();

private:
    bool handle(const std::string& line);  // false: quit
    void start(int size);
    void info(const std::string& args);
    void readBoard();
    void setRule(Rule rule);
    void think();
    Limits makeLimits() const;
    bool parseMove(const std::string& text, Cell& cell) const;
    void reply(const std::string& text);

    std::istream& in_;
    std::ostream& out_;
    std::unique_ptr<Board> board_;
    Searcher searcher_;
    Rule rule_ = Rule::Freestyle;
    Limits::Clock::time_point received_;
    int64_t turnMs_ = 30000;
    int64_t matchMs_ = 0;
    int64_t leftMs_ = INT32_MAX;
    uint64_t maxNodes_ = 0;
    int maxDepth_ = 64;
};
