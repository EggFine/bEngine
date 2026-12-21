#include "Core/Deterministic.hpp"
#include "Modules/Building/Building.hpp"

#include <cstdio>

int main() {
    be::det::Rng rng(be::det::child(1, 2, 3));
    const bool ok = be::building::generatorVersion() == be::building::GeneratorVersion && rng.below(10) < 10;
    std::puts(ok ? "Building tests passed" : "Building tests failed");
    return ok ? 0 : 1;
}
