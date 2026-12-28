#include <iostream>
#include <memory>

#include "protocol.h"

// Entry point. All the work is done by Protocol, which reads commands until END.
// The optional argument is a network file, see net.h.
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    auto net = std::make_unique<Net>();
    Protocol protocol(std::cin, std::cout);
    if (argc > 1) {
        if (!net->load(argv[1])) {
            std::cerr << "cannot load the network " << argv[1] << '\n';
            return 1;
        }
        protocol.setNet(net.get());
    }
    protocol.run();
}
