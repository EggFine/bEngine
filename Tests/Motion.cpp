#include "Modules/Motion/Motion.hpp"

#include <cstdio>

int main() {
    const bool ok = be::motion::libraryVersion() == be::motion::LibraryVersion;
    std::puts(ok ? "Motion tests passed" : "Motion tests failed");
    return ok ? 0 : 1;
}
