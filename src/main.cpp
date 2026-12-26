#include <iostream>

#include "protocol.h"

// Entry point. All the work is done by Protocol, which reads commands until END.
int main() {
    std::ios::sync_with_stdio(false);
    Protocol(std::cin, std::cout).run();
}
