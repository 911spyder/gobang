#include <iostream>

#include "protocol.h"

int main() {
    std::ios::sync_with_stdio(false);
    Protocol(std::cin, std::cout).run();
}
