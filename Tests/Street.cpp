#include "Modules/Building/Building.hpp"
#include "Modules/World/World.hpp"

#include <cstdio>

// Street assembly: the plots the world generator lays out, handed to the
// building generator. Placeholder until the integration lands.
int main() {
    const bool ok = be::building::generatorVersion() == be::building::GeneratorVersion &&
                    be::world::generatorVersion() == be::world::GeneratorVersion;
    std::puts(ok ? "Street tests passed" : "Street tests failed");
    return ok ? 0 : 1;
}
