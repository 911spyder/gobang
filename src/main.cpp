#include <filesystem>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "protocol.h"

// The folder of the program, where its networks are. A tournament manager gives no arguments, and
// may start us in any folder.
static std::filesystem::path programFolder(const char* program) {
#ifdef _WIN32
    (void)program;
    wchar_t self[4096];
    DWORD length = GetModuleFileNameW(nullptr, self, 4096);
    std::filesystem::path path(std::wstring(self, length));
#else
    std::filesystem::path path(program);
#endif
    return path.parent_path();
}

// Entry point. All the work is done by Protocol, which reads commands until END.
// The optional argument is a network file to use for every board, see net.h; "none" plays without.
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    Protocol protocol(std::cin, std::cout);
    if (argc == 1) {
        protocol.setNetFolder(programFolder(argv[0]));
    } else if (std::string(argv[1]) != "none" && !protocol.setNet(argv[1])) {
        std::cerr << "cannot load the network " << argv[1] << '\n';
        return 1;
    }
    protocol.run();
}
