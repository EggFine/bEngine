#include "Platform/Paths.hpp"

#include <SDL3/SDL.h>
#include <memory>
#include <stdexcept>

namespace be {
std::filesystem::path basePath() {
    const auto* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    return fromUtf8(base);
}

std::filesystem::path prefPath(const char* projectId) {
    std::unique_ptr<char, decltype(&SDL_free)> dir(SDL_GetPrefPath("bEngine", projectId), SDL_free);
    if (!dir) throw std::runtime_error(SDL_GetError());
    return fromUtf8(dir.get());
}
} // namespace be
