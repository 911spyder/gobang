#include <filesystem>
#include <iostream>
#include <memory>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "protocol.h"

// The network next to the program. A tournament manager gives no arguments, and may start us in
// any folder.
static std::filesystem::path defaultNet(const char* program) {
#ifdef _WIN32
    (void)program;
    wchar_t self[4096];
    DWORD length = GetModuleFileNameW(nullptr, self, 4096);
    std::filesystem::path path(std::wstring(self, length));
#else
    std::filesystem::path path(program);
#endif
    return path.parent_path() / "freestyle15.bin";
}

// Entry point. All the work is done by Protocol, which reads commands until END.
// The optional argument is a network file, see net.h; "none" plays without one.
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    auto net = std::make_unique<Net>();
    Protocol protocol(std::cin, std::cout);
    bool given = argc > 1;
    std::filesystem::path file = given ? std::filesystem::path(argv[1]) : defaultNet(argv[0]);
    if (file != "none") {
        if (net->load(file)) {
            protocol.setNet(net.get());
        } else if (given) {
            std::cerr << "cannot load the network " << argv[1] << '\n';
            return 1;
        }
    }
    protocol.run();
}
