#include "Core/Deterministic.hpp"
#include "Modules/World/World.hpp"

#include <cstdio>

int main() {
    be::det::Rng rng(be::det::child(1, 2, 3));
    const bool ok = be::world::generatorVersion() == be::world::GeneratorVersion && rng.range(-3, 3) >= -3;
    std::puts(ok ? "World tests passed" : "World tests failed");
    return ok ? 0 : 1;
}
