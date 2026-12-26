#pragma once
#include <memory>
struct SDL_Renderer;
struct SDL_Texture;

namespace be {
struct Layer3D;
class CanvasPass {
  public:
    CanvasPass();
    ~CanvasPass();
    // False selects the portable rasterizer. The SDL device remains owned by SDL.
    bool render(SDL_Renderer*, SDL_Texture*, const Layer3D&);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace be
